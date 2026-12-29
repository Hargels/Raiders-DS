package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES30;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Hardware-accelerated ASTC/RGBA8 decoder for runtime-extracted RomFS map textures (AMAP format).
 * Runs on a background thread using an isolated 1x1 EGL14/GLES30 PBuffer context so it never
 * touches the game's Vulkan queue, and caches decoded WebP bitmaps under cacheDir/companion_maps/.
 */
final class AstcDecoder {
    private static final String TAG = "AlpineCompanionMap";
    private static final int MAX_OUT_WIDTH = 1024;

    // GL_COMPRESSED_RGBA_ASTC_*_KHR (non-SRGB so sampling into GL_RGBA8 FBO keeps sRGB 1:1)
    private static int glAstcFormat(int bw, int bh) {
        if (bw == 4  && bh == 4)  return 0x93B0;
        if (bw == 5  && bh == 4)  return 0x93B1;
        if (bw == 5  && bh == 5)  return 0x93B2;
        if (bw == 6  && bh == 5)  return 0x93B3;
        if (bw == 6  && bh == 6)  return 0x93B4;
        if (bw == 8  && bh == 5)  return 0x93B5;
        if (bw == 8  && bh == 6)  return 0x93B6;
        if (bw == 8  && bh == 8)  return 0x93B7;
        if (bw == 10 && bh == 5)  return 0x93B8;
        if (bw == 10 && bh == 6)  return 0x93B9;
        if (bw == 10 && bh == 8)  return 0x93BA;
        if (bw == 10 && bh == 10) return 0x93BB;
        if (bw == 12 && bh == 10) return 0x93BC;
        if (bw == 12 && bh == 12) return 0x93BD;
        return 0;
    }

    /**
     * A picture of the game's files with its transparency and colours as they are (Mario Kart World's course maps: white roads on nothing). loadOrExtract below is for Ocarina's
     * maps: it lays them on a dark ground and paints white out.
     */
    static synchronized Bitmap cut(Context ctx, String romfsRelPath) {
        File dir = new File(ctx.getCacheDir(), "companion_maps"); dir.mkdirs();
        String safe = romfsRelPath.replace('/', '_').replace('.', '_');
        File png = new File(dir, safe + "_cut.png");
        if (png.isFile()) { Bitmap b = BitmapFactory.decodeFile(png.getAbsolutePath()); if (b != null) return b; png.delete(); }
        File amap = new File(dir, safe + "_cut.amap");
        try {
            int rc = Native.ootExtractMap(romfsRelPath, amap.getAbsolutePath());
            if (rc != 0) { Log.w(TAG, romfsRelPath + ": not read, " + rc); return null; }
            Bitmap b = decodeAmapFile(amap, true); if (b == null) { Log.w(TAG, romfsRelPath + ": not decoded"); return null; }
            File tmp = new File(dir, safe + "_cut.tmp");
            try (FileOutputStream o = new FileOutputStream(tmp)) { b.compress(Bitmap.CompressFormat.PNG, 100, o); }
            if (!tmp.renameTo(png)) tmp.delete();
            return b;
        } catch (Throwable t) { Log.w(TAG, romfsRelPath + ": " + t); return null; } finally { amap.delete(); }
    }
    static synchronized Bitmap loadOrExtract(Context ctx, String romfsRelPath) {
        if (ctx == null || romfsRelPath == null || romfsRelPath.isEmpty()) return null;
        File dir = new File(ctx.getCacheDir(), "companion_maps");
        if (!dir.exists()) dir.mkdirs();

        String safe = romfsRelPath.replace('/', '_').replace('.', '_');
        File webpFile = new File(dir, safe + "_v2.webp");
        if (webpFile.isFile() && webpFile.length() > 128) {
            Bitmap cached = BitmapFactory.decodeFile(webpFile.getAbsolutePath());
            if (cached != null) return cached;
            webpFile.delete();
        }

        File amapFile = new File(dir, safe + ".amap");
        int rc = Native.ootExtractMap(romfsRelPath, amapFile.getAbsolutePath());
        if (rc != 0 || !amapFile.isFile()) {
            Log.w(TAG, "ootExtractMap failed rc=" + rc + " for " + romfsRelPath);
            amapFile.delete();
            return null;
        }

        Bitmap bmp = null;
        try {
            bmp = decodeAmapFile(amapFile, false);
            if (bmp != null) {
                File tmp = new File(dir, safe + ".webp.tmp");
                try (FileOutputStream fos = new FileOutputStream(tmp)) {
                    bmp.compress(Bitmap.CompressFormat.WEBP, 88, fos);
                }
                if (!tmp.renameTo(webpFile)) tmp.delete();
            }
        } catch (Throwable t) {
            Log.w(TAG, "decodeAmapFile failed for " + romfsRelPath + ": " + t);
        } finally {
            amapFile.delete();
        }
        return bmp;
    }

    /** A map as the game draws it, on nothing (for its parchment), at most max wide; kept in the cache like the others */
    static synchronized Bitmap sheet(Context ctx, String rel, int max) {
        File dir = new File(ctx.getCacheDir(), "companion_maps"); dir.mkdirs(); String safe = rel.replace('/', '_').replace('.', '_') + "_on" + max;
        File kept = new File(dir, safe + ".webp"), amap = new File(dir, safe + ".amap");
        if (kept.isFile()) { Bitmap b = BitmapFactory.decodeFile(kept.getPath()); if (b != null) return b; kept.delete(); }
        try {
            int rc = Native.ootExtractMap(rel, amap.getPath()); if (rc != 0) { Log.w(TAG, rel + ": not read, " + rc); return null; }
            Bitmap b = decodeAmapFile(amap, true, max); if (b == null) return null;
            File tmp = new File(dir, safe + ".tmp"); try (FileOutputStream o = new FileOutputStream(tmp)) { b.compress(Bitmap.CompressFormat.WEBP, 90, o); } if (!tmp.renameTo(kept)) tmp.delete(); return b;
        } catch (Throwable t) { Log.w(TAG, rel + ": " + t); return null; } finally { amap.delete(); }
    }

    /**
     * Several pictures of one large file of the game's: want holds a name and the most its width may be, for each. tmp is a file to work with. A picture of one channel comes as white
     * with its value as the alpha. What is not there, or not read, is missing from the answer.
     */
    static synchronized Map<String, Bitmap> pictures(String rel, File tmp, Object[][] want) {
        Map<String, Bitmap> out = new LinkedHashMap<>(); Map<String, Integer> most = new HashMap<>(); StringBuilder names = new StringBuilder(); for (Object[] w : want) { most.put((String) w[0], (Integer) w[1]); names.append(w[0]).append('\n'); }
        int rc = Native.gamePictures(rel, names.toString(), tmp.getPath()); if (rc <= 0) { Log.w(TAG, rel + ": no pictures, " + rc); return out; }
        try (RandomAccessFile f = new RandomAccessFile(tmp, "r"); Gles gl = new Gles()) {
            byte[] h = new byte[8]; f.readFully(h); ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN); if (b.getInt() != 0x53434950) return out;   // "PICS"
            for (int n = b.getInt(); n > 0; n--) {
                byte[] e = new byte[88]; f.readFully(e); ByteBuffer x = ByteBuffer.wrap(e).order(ByteOrder.LITTLE_ENDIAN); int l = 0; while (l < 64 && e[l] != 0) l++; String name = new String(e, 0, l, StandardCharsets.UTF_8);
                int w = x.getInt(64), t = x.getInt(68), fmt = x.getInt(72), bw = x.getInt(76), bh = x.getInt(80), size = x.getInt(84); if (w < 1 || t < 1 || w > 8192 || t > 8192 || size < 1 || size > f.length()) return out;
                byte[] d = new byte[size]; f.readFully(d); Integer max = most.get(name); if (max == null) continue; int ow = Math.min(w, max), oh = Math.max(1, Math.round((float) t * ow / w)); Bitmap p = null;
                if (fmt == 0x0201) {
                    int[] c = new int[w]; p = Bitmap.createBitmap(w, t, Bitmap.Config.ARGB_8888); for (int y = 0; y < t; y++) { for (int i = 0; i < w; i++) c[i] = (d[y * w + i] & 255) << 24 | 0xFFFFFF; p.setPixels(c, 0, w, 0, y, w, 1); }
                    if (ow < w) p = Bitmap.createScaledBitmap(p, ow, oh, true);
                } else if (gl.ok && glAstcFormat(bw, bh) != 0) { ByteBuffer q = ByteBuffer.allocateDirect(size).order(ByteOrder.nativeOrder()); q.put(d); q.position(0); p = gl.draw(q, size, glAstcFormat(bw, bh), w, t, ow, oh, true); }
                if (p != null) out.put(name, p);
            }
        } catch (IOException | RuntimeException e) { Log.w(TAG, rel + ": " + e); }
        return out;
    }

    private static Bitmap decodeAmapFile(File file, boolean cut) throws Exception { return decodeAmapFile(file, cut, MAX_OUT_WIDTH); }
    private static Bitmap decodeAmapFile(File file, boolean cut, int max) throws Exception {
        byte[] all = new byte[(int) file.length()];
        try (FileInputStream fis = new FileInputStream(file)) {
            int off = 0;
            while (off < all.length) {
                int r = fis.read(all, off, all.length - off);
                if (r <= 0) break;
                off += r;
            }
        }
        if (all.length < 24) return null;
        ByteBuffer hdr = ByteBuffer.wrap(all, 0, 24).order(ByteOrder.LITTLE_ENDIAN);
        int magic = hdr.getInt();
        if (magic != 0x50414D41) return null; // "AMAP"
        int w = hdr.getInt();
        int h = hdr.getInt();
        int fmt = hdr.getInt();
        int bw = hdr.getInt();
        int bh = hdr.getInt();
        if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return null;

        int dataLen = all.length - 24;
        if ((fmt >>> 8) == 0x0b) {
            if (dataLen < w * h * 4) return null;
            if (cut) for (int i = 24; i < 24 + w * h * 4; i += 4) { int a = all[i + 3] & 255; for (int k = 0; k < 3; k++) all[i + k] = (byte) ((all[i + k] & 255) * a / 255); }   // (a bitmap holds its colours times their alpha)
            Bitmap bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
            bmp.copyPixelsFromBuffer(ByteBuffer.wrap(all, 24, w * h * 4));
            return bmp;
        }

        int code = fmt >>> 8, glFmt = code == 0x1a ? 0x83F1 : code == 0x1b ? 0x83F2 : code == 0x1c ? 0x83F3 : code == 0x20 ? 0x8E8C : glAstcFormat(bw, bh);   // (BC1, 2, 3 and 7 where the driver has them)
        if (glFmt == 0) {
            Log.w(TAG, "Unsupported ASTC block " + bw + "x" + bh + " fmt=0x" + Integer.toHexString(fmt));
            return null;
        }

        int outW = Math.min(w, max);
        int outH = Math.max(1, Math.round((float) h * outW / (float) w));
        ByteBuffer texData = ByteBuffer.allocateDirect(dataLen).order(ByteOrder.nativeOrder());
        texData.put(all, 24, dataLen);
        texData.position(0);
        return decodeAstcGles(texData, dataLen, glFmt, w, h, outW, outH, cut);
    }

    private static Bitmap decodeAstcGles(ByteBuffer texData, int dataLen, int glFmt,
                                         int w, int h, int outW, int outH, boolean cut) {
        try (Gles g = new Gles()) { return g.ok ? g.draw(texData, dataLen, glFmt, w, h, outW, outH, cut) : null; }
    }

    /** A GL context of its own on this thread, for one picture or a run of them */
    private static final class Gles implements AutoCloseable {
        private final EGLDisplay dpy = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        private EGLContext ctx = EGL14.EGL_NO_CONTEXT;
        private EGLSurface surf = EGL14.EGL_NO_SURFACE;
        private boolean up;
        final boolean ok;

        Gles() { ok = open(); if (!ok) close(); }

        private boolean open() {
            if (dpy == EGL14.EGL_NO_DISPLAY) return false;
            int[] ver = new int[2];
            if (!EGL14.eglInitialize(dpy, ver, 0, ver, 1)) return false;
            up = true;
            int[] cfgAttribs = {
                EGL14.EGL_RENDERABLE_TYPE, 0x0040, // EGL_OPENGL_ES3_BIT_KHR
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8,
                EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_NONE
            };
            EGLConfig[] cfgs = new EGLConfig[1];
            int[] nCfg = new int[1];
            if (!EGL14.eglChooseConfig(dpy, cfgAttribs, 0, cfgs, 0, 1, nCfg, 0) || nCfg[0] < 1) return false;
            int[] ctxAttribs = { EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE };
            ctx = EGL14.eglCreateContext(dpy, cfgs[0], EGL14.EGL_NO_CONTEXT, ctxAttribs, 0);
            int[] pbufAttribs = { EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE };
            surf = EGL14.eglCreatePbufferSurface(dpy, cfgs[0], pbufAttribs, 0);
            return ctx != EGL14.EGL_NO_CONTEXT && surf != EGL14.EGL_NO_SURFACE && EGL14.eglMakeCurrent(dpy, surf, surf, ctx);
        }

        @Override public void close() {
            if (!up) return;
            up = false;
            EGL14.eglMakeCurrent(dpy, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
            if (surf != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(dpy, surf);
            if (ctx != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(dpy, ctx);
            EGL14.eglTerminate(dpy);
        }

        Bitmap draw(ByteBuffer texData, int dataLen, int glFmt, int w, int h, int outW, int outH, boolean cut) {
            int[] tex = new int[2];
            GLES30.glGenTextures(2, tex, 0);
            // Source ASTC texture
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex[0]);
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR);
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_LINEAR);
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE);
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE);
            GLES30.glCompressedTexImage2D(GLES30.GL_TEXTURE_2D, 0, glFmt, w, h, 0, dataLen, texData);
            if (GLES30.glGetError() != GLES30.GL_NO_ERROR) {
                GLES30.glDeleteTextures(2, tex, 0);
                return null;
            }

            // Target RGBA8 texture + FBO
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex[1]);
            GLES30.glTexImage2D(GLES30.GL_TEXTURE_2D, 0, GLES30.GL_RGBA8, outW, outH, 0,
                    GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, null);
            int[] fbo = new int[1];
            GLES30.glGenFramebuffers(1, fbo, 0);
            GLES30.glBindFramebuffer(GLES30.GL_FRAMEBUFFER, fbo[0]);
            GLES30.glFramebufferTexture2D(GLES30.GL_FRAMEBUFFER, GLES30.GL_COLOR_ATTACHMENT0,
                    GLES30.GL_TEXTURE_2D, tex[1], 0);
            if (GLES30.glCheckFramebufferStatus(GLES30.GL_FRAMEBUFFER) != GLES30.GL_FRAMEBUFFER_COMPLETE) {
                GLES30.glDeleteFramebuffers(1, fbo, 0);
                GLES30.glDeleteTextures(2, tex, 0);
                return null;
            }

            int prog = buildBlitProgram(cut);
            if (prog == 0) {
                GLES30.glDeleteFramebuffers(1, fbo, 0);
                GLES30.glDeleteTextures(2, tex, 0);
                return null;
            }

            GLES30.glViewport(0, 0, outW, outH);
            GLES30.glClearColor(0.043f, 0.055f, 0.078f, 1.0f); // #0B0E14 OLED dark
            GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT);
            GLES30.glUseProgram(prog);
            GLES30.glActiveTexture(GLES30.GL_TEXTURE0);
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex[0]);
            GLES30.glUniform1i(GLES30.glGetUniformLocation(prog, "uTex"), 0);
            GLES30.glDrawArrays(GLES30.GL_TRIANGLES, 0, 3);
            GLES30.glFinish();

            ByteBuffer pixels = ByteBuffer.allocateDirect(outW * outH * 4).order(ByteOrder.nativeOrder());
            GLES30.glReadPixels(0, 0, outW, outH, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, pixels);
            pixels.position(0);

            GLES30.glDeleteProgram(prog);
            GLES30.glDeleteFramebuffers(1, fbo, 0);
            GLES30.glDeleteTextures(2, tex, 0);

            Bitmap bmp = Bitmap.createBitmap(outW, outH, Bitmap.Config.ARGB_8888);
            bmp.copyPixelsFromBuffer(pixels);
            return bmp;
        }
    }

    private static int buildBlitProgram(boolean cut) {
        final String vsSrc =
            "#version 300 es\n" +
            "out vec2 vUv;\n" +
            "void main() {\n" +
            "  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n" +
            "  vUv = p;\n" +
            "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n" +
            "}\n";
        final String fsSrc =
            "#version 300 es\n" +
            "precision mediump float;\n" +
            "in vec2 vUv;\n" +
            "uniform sampler2D uTex;\n" +
            "out vec4 fragColor;\n" +
            "void main() {\n" +
            "  vec4 c = texture(uTex, vUv);\n" +
            "  vec3 bg = vec3(0.043, 0.055, 0.078);\n" +
            "  // Composite transparent edges over OLED dark #0B0E14\n" +
            "  vec3 rgb = mix(bg, c.rgb, c.a);\n" +
            "  // Softly key out harsh pure-white empty map borders into OLED dark\n" +
            "  float mn = min(rgb.r, min(rgb.g, rgb.b));\n" +
            "  float mx = max(rgb.r, max(rgb.g, rgb.b));\n" +
            "  float whiteMask = smoothstep(0.86, 0.96, mn) * (1.0 - smoothstep(0.04, 0.12, mx - mn));\n" +
            "  rgb = mix(rgb * 0.90, bg, whiteMask);\n" +
            "  fragColor = vec4(rgb, 1.0);\n" +
            "}\n";
        final String fsCut = "#version 300 es\nprecision highp float;\nin vec2 vUv;\nuniform sampler2D uTex;\nout vec4 fragColor;\nvoid main() { vec4 c = texture(uTex, vUv); fragColor = vec4(c.rgb * c.a, c.a); }\n";
        int vs = compileShader(GLES30.GL_VERTEX_SHADER, vsSrc);
        int fs = compileShader(GLES30.GL_FRAGMENT_SHADER, cut ? fsCut : fsSrc);
        if (vs == 0 || fs == 0) return 0;
        int prog = GLES30.glCreateProgram();
        GLES30.glAttachShader(prog, vs);
        GLES30.glAttachShader(prog, fs);
        GLES30.glLinkProgram(prog);
        GLES30.glDeleteShader(vs);
        GLES30.glDeleteShader(fs);
        int[] ok = new int[1];
        GLES30.glGetProgramiv(prog, GLES30.GL_LINK_STATUS, ok, 0);
        if (ok[0] == 0) { GLES30.glDeleteProgram(prog); return 0; }
        return prog;
    }

    private static int compileShader(int type, String src) {
        int s = GLES30.glCreateShader(type);
        GLES30.glShaderSource(s, src);
        GLES30.glCompileShader(s);
        int[] ok = new int[1];
        GLES30.glGetShaderiv(s, GLES30.GL_COMPILE_STATUS, ok, 0);
        if (ok[0] == 0) { GLES30.glDeleteShader(s); return 0; }
        return s;
    }
}
