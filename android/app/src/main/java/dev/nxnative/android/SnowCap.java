package dev.nxnative.android;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.drawable.Drawable;

/** A drift of snow lying along the top of a picture, drawn over it (Alpine's Christmas look, Season): Home's cover */
final class SnowCap extends Drawable {
    private final float d;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);

    SnowCap(float density) { d = density; }

    @Override public void draw(Canvas c) {
        Rect b = getBounds();
        if (b.width() < 1) return;
        Path s = edge(b, 0), under = edge(b, 2.4f * d);
        p.setShader(null);
        p.setColor(0x33082018);   // its shadow on the picture
        c.drawPath(under, p);
        p.setAlpha(255);
        p.setShader(new LinearGradient(0, b.top, 0, b.top + 17 * d, 0xFFFFFFFF, 0xFFDCEBF0, Shader.TileMode.CLAMP));
        c.drawPath(s, p);
    }

    /** The drift's lower edge: long soft waves with a few deeper drops */
    private Path edge(Rect b, float down) {
        Path s = new Path();
        s.moveTo(b.left, b.top - d);
        for (int i = 0; i <= 48; i++) {
            float u = i / 48f, y = 8 + 3.2f * (float) Math.sin(u * 11 + 0.6) + 2.2f * (float) Math.sin(u * 27 + 2) + 4.5f * (float) Math.pow(Math.max(0, Math.sin(u * 7.5 + 4)), 6);
            s.lineTo(b.left + u * b.width(), b.top + y * d + down);
        }
        s.lineTo(b.right, b.top - d);
        s.close();
        return s;
    }

    @Override public void setAlpha(int a) { p.setAlpha(a); }
    @Override public void setColorFilter(ColorFilter f) { p.setColorFilter(f); }
    @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
}
