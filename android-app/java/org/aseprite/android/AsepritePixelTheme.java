package org.aseprite.android;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;

/**
 * Authentic Aseprite pixel-art Light & Dark theme palette derived directly
 * from Aseprite's built-in theme.xml and dark/theme.xml, plus crisp
 * nearest-neighbor pixel-bevel drawing primitives (zero Material/glassmorphism).
 */
public final class AsepritePixelTheme {

    public final boolean isDark;
    public final int barBg;
    public final int borderOuter;
    public final int divider;
    public final int btnFace;
    public final int btnHighlight;
    public final int btnShadow;
    public final int btnPressedFace;
    public final int btnActiveFace;
    public final int btnActiveHighlight;
    public final int btnActiveShadow;
    public final int textNormal;
    public final int textActive;
    public final int accentDot;
    public final int tooltipFace;
    public final int tooltipHighlight;
    public final int tooltipShadow;
    public final int tooltipText;

    private AsepritePixelTheme(
            boolean isDark,
            int barBg,
            int borderOuter,
            int divider,
            int btnFace,
            int btnHighlight,
            int btnShadow,
            int btnPressedFace,
            int btnActiveFace,
            int btnActiveHighlight,
            int btnActiveShadow,
            int textNormal,
            int textActive,
            int accentDot,
            int tooltipFace,
            int tooltipHighlight,
            int tooltipShadow,
            int tooltipText) {
        this.isDark = isDark;
        this.barBg = barBg;
        this.borderOuter = borderOuter;
        this.divider = divider;
        this.btnFace = btnFace;
        this.btnHighlight = btnHighlight;
        this.btnShadow = btnShadow;
        this.btnPressedFace = btnPressedFace;
        this.btnActiveFace = btnActiveFace;
        this.btnActiveHighlight = btnActiveHighlight;
        this.btnActiveShadow = btnActiveShadow;
        this.textNormal = textNormal;
        this.textActive = textActive;
        this.accentDot = accentDot;
        this.tooltipFace = tooltipFace;
        this.tooltipHighlight = tooltipHighlight;
        this.tooltipShadow = tooltipShadow;
        this.tooltipText = tooltipText;
    }

    /** Exact Aseprite default Light Mode palette (theme.xml). */
    public static final AsepritePixelTheme LIGHT = new AsepritePixelTheme(
            false,
            0xFF7D929E, // Aseprite slate workspace border
            0xFF1C1A18, // crisp pixel outer outline
            0xFF566873, // group divider
            0xFFD3CBBE, // exact theme.xml "face"
            0xFFF4EFE6, // top/left pixel bevel highlight
            0xFF8E8577, // bottom/right pixel bevel shadow
            0xFFB8AFA0, // pressed face
            0xFF655561, // active/toggled Aseprite plum-slate
            0xFF857380, // active highlight
            0xFF3E333B, // active shadow
            0xFF1C1A18, // normal crisp dark pixel text
            0xFFFFFFFF, // active light pixel text
            0xFFD94A4A, // subtle active indicator pixel
            0xFFFFFF7D, // exact theme.xml "tooltip_face"
            0xFFFFFFC8, // tooltip inner highlight
            0xFFD4C955, // tooltip inner shadow
            0xFF000000  // exact theme.xml "tooltip_text"
    );

    /** Exact Aseprite default-dark Dark Mode palette (dark/theme.xml). */
    public static final AsepritePixelTheme DARK = new AsepritePixelTheme(
            true,
            0xFF1D1E22, // Aseprite dark chrome bar
            0xFF0E0E10, // crisp outer outline
            0xFF3A3C44, // group divider
            0xFF2C2C30, // exact dark/theme.xml "face"
            0xFF484A52, // top/left pixel bevel highlight
            0xFF16161A, // bottom/right pixel bevel shadow
            0xFF3C3E46, // pressed face
            0xFFE1B85F, // exact dark/theme.xml "selected" gold
            0xFFF2D28B, // active highlight
            0xFF9C7A32, // active shadow
            0xFFD0D2D8, // crisp silver pixel text
            0xFF16161A, // dark text on gold active button
            0xFFE1B85F, // active indicator pixel
            0xFF4069C2, // exact dark/theme.xml "tooltip_face"
            0xFF5E86DE, // tooltip inner highlight
            0xFF2B4B94, // tooltip inner shadow
            0xFFE4E9F2  // crisp dark-mode tooltip text
    );

    /**
     * Reads [theme] selected = ... from Aseprite's aseprite.ini so the
     * Tablet Mode dock automatically matches Light or Dark Mode live.
     */
    public static boolean detectDarkMode(File externalFilesDir) {
        if (externalFilesDir == null) {
            return false;
        }
        File ini = new File(externalFilesDir, ".config/aseprite/aseprite.ini");
        if (!ini.isFile()) {
            return false;
        }
        boolean inTheme = false;
        BufferedReader reader = null;
        try {
            reader = new BufferedReader(new FileReader(ini));
            String line;
            while ((line = reader.readLine()) != null) {
                String trimmed = line.trim();
                if (trimmed.startsWith("[")) {
                    inTheme = trimmed.equalsIgnoreCase("[theme]");
                } else if (inTheme && trimmed.startsWith("selected")) {
                    int eq = trimmed.indexOf('=');
                    if (eq >= 0) {
                        String val = trimmed.substring(eq + 1).trim().toLowerCase();
                        return val.contains("dark");
                    }
                }
            }
        } catch (Exception ignored) {
        } finally {
            if (reader != null) {
                try {
                    reader.close();
                } catch (Exception ignored) {
                }
            }
        }
        return false;
    }

    /**
     * Draws an authentic Aseprite stepped-pixel beveled button (1px black
     * stepped corners, crisp top/left highlight, bottom/right shadow).
     */
    public static void drawPixelButton(
            Canvas canvas,
            Paint paint,
            AsepritePixelTheme t,
            int left,
            int top,
            int right,
            int bottom,
            int px,
            boolean active,
            boolean pressed) {
        paint.setAntiAlias(false);
        paint.setStyle(Paint.Style.FILL);

        // Stepped 1-unit outer border (pixel-art rounded corners, no diagonals)
        paint.setColor(t.borderOuter);
        canvas.drawRect(left + px, top, right - px, top + px, paint);          // top
        canvas.drawRect(left + px, bottom - px, right - px, bottom, paint);    // bottom
        canvas.drawRect(left, top + px, left + px, bottom - px, paint);        // left
        canvas.drawRect(right - px, top + px, right, bottom - px, paint);      // right

        int il = left + px;
        int it = top + px;
        int ir = right - px;
        int ib = bottom - px;

        // Fill interior face
        int face = active ? t.btnActiveFace : (pressed ? t.btnPressedFace : t.btnFace);
        paint.setColor(face);
        canvas.drawRect(il, it, ir, ib, paint);

        // 3D pixel bevel (inverted when pressed or toggled active)
        int hi = active ? t.btnActiveHighlight : t.btnHighlight;
        int sh = active ? t.btnActiveShadow : t.btnShadow;
        if (pressed || active) {
            int tmp = hi;
            hi = sh;
            sh = tmp;
        }
        paint.setColor(hi);
        canvas.drawRect(il, it, ir, it + px, paint);        // top highlight
        canvas.drawRect(il, it, il + px, ib, paint);        // left highlight
        paint.setColor(sh);
        canvas.drawRect(il, ib - px, ir, ib, paint);        // bottom shadow
        canvas.drawRect(ir - px, it, ir, ib, paint);        // right shadow
    }

    public static Paint createPixelTextPaint(float textSizePx) {
        Paint p = new Paint();
        p.setAntiAlias(false);
        p.setTypeface(Typeface.MONOSPACE);
        p.setFakeBoldText(true);
        p.setTextSize(textSizePx);
        p.setTextAlign(Paint.Align.CENTER);
        return p;
    }
}
