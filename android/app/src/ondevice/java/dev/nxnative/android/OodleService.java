package dev.nxnative.android;

import android.app.Service;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.RemoteException;
import android.util.Log;

import java.io.Closeable;
import java.io.File;
import java.io.IOException;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * The game's own Oodle decoder for Prepare's split (Unreal games keep their shaders in archives only it reads: docs/reference/shaders.md). It is a process of its own (:decode): the host
 * loads the pack's code as for play and serves requests on two pipes before anything of the game starts (hle_oodle.c, DM_OODLE_SERVE; on a computer the packer starts the host as a program,
 * which an app cannot do). It ends with its requests, or when PackService lets go of it.
 */
public final class OodleService extends Service {
    private static final String TAG = "nxpack";

    @Override public IBinder onBind(Intent i) {
        return new Binder() {
            @Override protected boolean onTransact(int code, Parcel in, Parcel out, int flags) throws RemoteException {
                if (code != FIRST_CALL_TRANSACTION) return super.onTransact(code, in, out, flags);
                String id = in.readString(), pack = in.readString(), log = in.readString(), why = null;
                ParcelFileDescriptor ask = ParcelFileDescriptor.CREATOR.createFromParcel(in), answer = ParcelFileDescriptor.CREATOR.createFromParcel(in);
                try {
                    Native.load(id);
                    int r = Native.decode(pack, ask.detachFd(), answer.detachFd(), log);
                    if (r != 0) why = "the decoder did not start (" + r + ")";
                } catch (RuntimeException | UnsatisfiedLinkError e) {
                    why = String.valueOf(e.getMessage());
                }
                out.writeString(why);
                return true;
            }
        };
    }

    @Override public boolean onUnbind(Intent i) {
        Process.killProcess(Process.myPid());   // one host per process: the next Prepare gets a new one
        return false;
    }

    /** The decoder while a split runs: fds is what the packer reads (DM_OODLE_FDS); close ends the process */
    static final class Host implements Closeable, ServiceConnection {
        String fds;
        private final Context c;
        private final CountDownLatch up = new CountDownLatch(1);
        private volatile IBinder binder;
        private ParcelFileDescriptor ask, answer;
        private boolean bound;

        private Host(Context c) { this.c = c; }
        java.io.FileDescriptor ask() { return ask.getFileDescriptor(); }
        java.io.FileDescriptor answer() { return answer.getFileDescriptor(); }

        /** Not on the main thread. Throws IOException with the reason when it does not start */
        static Host start(Context c, String id, File pack, File log) throws IOException {
            Host h = new Host(c);
            ParcelFileDescriptor[] a = null, b = null;
            Parcel in = Parcel.obtain(), out = Parcel.obtain();
            try {
                h.bound = c.bindService(new Intent(c, OodleService.class), h, Context.BIND_AUTO_CREATE | Context.BIND_IMPORTANT);
                if (!h.bound || !h.up.await(30, TimeUnit.SECONDS)) throw new IOException("the decoder's process did not start");
                a = ParcelFileDescriptor.createPipe();
                b = ParcelFileDescriptor.createPipe();
                in.writeString(id); in.writeString(pack.getPath()); in.writeString(log.getPath());
                a[0].writeToParcel(in, 0); b[1].writeToParcel(in, 0);
                h.binder.transact(IBinder.FIRST_CALL_TRANSACTION, in, out, 0);
                String why = out.readString();
                if (why != null) throw new IOException(why);
                h.ask = a[1]; h.answer = b[0];
                h.fds = h.ask.getFd() + ":" + h.answer.getFd();
                return h;
            } catch (InterruptedException | RemoteException e) {
                h.close();
                throw new IOException("the decoder's process ended: " + e);
            } catch (IOException e) {
                h.close();
                throw e;
            } finally {
                in.recycle(); out.recycle();
                shut(a == null ? null : a[0]); shut(b == null ? null : b[1]);   // the other process has its own
                if (h.ask == null) { shut(a == null ? null : a[1]); shut(b == null ? null : b[0]); }
            }
        }

        private static void shut(ParcelFileDescriptor p) {
            if (p != null) try { p.close(); } catch (IOException e) { Log.w(TAG, "decoder pipe: " + e); }
        }

        @Override public void onServiceConnected(ComponentName n, IBinder b) { binder = b; up.countDown(); }
        @Override public void onServiceDisconnected(ComponentName n) {}

        @Override public void close() {
            shut(ask); shut(answer);
            if (bound) { bound = false; c.unbindService(this); }
        }
    }
}
