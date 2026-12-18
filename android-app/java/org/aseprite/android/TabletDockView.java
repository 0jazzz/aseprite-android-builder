package org.aseprite.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

/**
 * Authentic Aseprite-styled Left-Edge Vertical Pixel-Art Icon Rail +
 * 1.0s stylus-hover pixel tooltips + Aseprite-styled Tablet Mod Menu +
 * PC Mode mini toggle chip.
 *
 * Layout fills the full vertical height cleanly in 3 logical studio zones
 * (zero dead vertical void):
 *   - Top zone:    Undo, Redo, Shift, Alt (Eyedropper), Ctrl, Hand (Pan)
 *   - Middle zone: Pen-Only, Brush +, Brush -, Flip H, Deselect, Grid
 *   - Bottom zone: Timeline, Keyboard, Mod Menu (gear), PC Mode
 */
public final class TabletDockView extends View {

    public static final String[] STYLUS_ACTION_NAMES = {
            "BRUSH / ERASER",
            "EYEDROPPER",
            "UNDO",
            "RIGHT CLICK",
            "PAN (HAND)",
            "OFF"
    };

    public interface Listener {
        void onShortcut(int keyCode, int metaState);
        void onStickyModifiersChanged(int metaState);
        void onSpaceHoldChanged(boolean held);
        void onStylusOnlyChanged(boolean enabled);
        void onPalmRejectChanged(boolean enabled);
        void onMultiFingerUndoChanged(boolean enabled);
        void onStylusButtonsChanged(int primaryAction, int secondaryAction);
        boolean isStylusInProximity();
        void onToggleKeyboard();
        void onModeChanged(boolean tabletMode);
        void onOverlayWidthChanged();
    }

    private static final class RailButton {
        final String id;
        final String label;
        final String tooltip;
        final String[] icon;
        final boolean isToggle;
        final int zone; // 0 = top, 1 = middle, 2 = bottom, 3 = mod menu
        boolean active;
        boolean pressed;
        final Rect bounds = new Rect();

        RailButton(String id, String label, String tooltip, String[] icon, boolean isToggle, int zone) {
            this.id = id;
            this.label = label;
            this.tooltip = tooltip;
            this.icon = icon;
            this.isToggle = isToggle;
            this.zone = zone;
        }
    }

    private static final long HOVER_TOOLTIP_DELAY_MS = 1000L;

    private final Listener listener;
    private final List<RailButton> railButtons = new ArrayList<>();
    private final List<RailButton> modMenuButtons = new ArrayList<>();
    private final Paint drawPaint = new Paint();
    private final Paint textPaint;
    private final Paint smallTextPaint;
    private final Paint tooltipTextPaint;
    private final Rect modPanel = new Rect();
    private final Rect testerBox = new Rect();
    private final Handler handler = new Handler(Looper.getMainLooper());

    private AsepritePixelTheme theme = AsepritePixelTheme.LIGHT;
    private boolean tabletMode = true;
    private boolean modMenuOpen = false;
    private boolean pcChipPressed = false;

    // Mod Menu settings state
    private boolean palmRejectEnabled = true;
    private boolean multiFingerUndoEnabled = true;
    private int stylusPrimaryAction = 0;   // BRUSH / ERASER
    private int stylusSecondaryAction = 1; // EYEDROPPER
    private String lastStylusTestEvent = "Tap/press pen button...";

    // 1.0s stylus-hover tooltip state
    private RailButton hoveredButton = null;
    private RailButton tooltipButton = null;
    private final Runnable showTooltipTask = new Runnable() {
        @Override
        public void run() {
            if (hoveredButton != null && !modMenuOpen && tabletMode) {
                tooltipButton = hoveredButton;
                if (listener != null) {
                    listener.onOverlayWidthChanged();
                }
                invalidate();
            }
        }
    };

    private final int railWidthPx;
    private final int modPanelWidthPx;
    private final int tooltipMaxWidthPx;
    private final int chipSizePx;
    private final int pixelUnit;
    private final int iconScalePx;
    private final int[] dividerY = new int[2];
    private RailButton activePointerBtn = null;

    public TabletDockView(
            Context context,
            Listener listener,
            boolean initialTabletMode,
            boolean initialStylusOnly,
            boolean initialPalmReject,
            boolean initialMultiFingerUndo,
            int initialStylusPrimary,
            int initialStylusSecondary) {
        super(context);
        this.listener = listener;
        this.tabletMode = initialTabletMode;
        this.palmRejectEnabled = initialPalmReject;
        this.multiFingerUndoEnabled = initialMultiFingerUndo;
        this.stylusPrimaryAction = clampAction(initialStylusPrimary);
        this.stylusSecondaryAction = clampAction(initialStylusSecondary);

        float density = context.getResources().getDisplayMetrics().density;
        this.pixelUnit = Math.max(2, Math.round(density * 1.5f));
        this.railWidthPx = Math.round(density * 46.0f);
        this.modPanelWidthPx = Math.round(density * 238.0f);
        this.tooltipMaxWidthPx = Math.round(density * 224.0f);
        this.chipSizePx = Math.round(density * 38.0f);
        this.iconScalePx = Math.max(3, Math.round(density * 2.0f));
        this.textPaint = AsepritePixelTheme.createPixelTextPaint(density * 11.0f);
        this.smallTextPaint = AsepritePixelTheme.createPixelTextPaint(density * 9.8f);
        this.tooltipTextPaint = AsepritePixelTheme.createPixelTextPaint(density * 10.5f);
        this.tooltipTextPaint.setTextAlign(Paint.Align.LEFT);

        // Zone 0 (Top): Core Editing & Modifiers (2-line Aseprite-style tooltips)
        railButtons.add(new RailButton("undo", "UNDO", "Undo (Ctrl+Z)\nUndo the last canvas action", AsepritePixelIcons.ICON_UNDO, false, 0));
        railButtons.add(new RailButton("redo", "REDO", "Redo (Ctrl+Y)\nRedo the last undone action", AsepritePixelIcons.ICON_REDO, false, 0));
        railButtons.add(new RailButton("shift", "SHIFT", "Shift Hold\nConstrain lines, shapes & angles", AsepritePixelIcons.ICON_SHIFT, true, 0));
        railButtons.add(new RailButton("alt", "ALT", "Eyedropper Hold (Alt)\nPick color from canvas while held", AsepritePixelIcons.ICON_EYEDROPPER, true, 0));
        railButtons.add(new RailButton("ctrl", "CTRL", "Ctrl Hold\nMove selection or snap to grid", AsepritePixelIcons.ICON_CTRL, true, 0));
        railButtons.add(new RailButton("hand", "HAND", "Hand / Pan (Space)\nDrag canvas to pan viewport", AsepritePixelIcons.ICON_HAND, true, 0));

        // Zone 1 (Middle): Canvas & Brush Quick-Actions
        RailButton penBtn = new RailButton("pen", "PEN", "Stylus-Only Mode\nStylus draws, finger pans & clicks UI", AsepritePixelIcons.ICON_PEN, true, 1);
        penBtn.active = initialStylusOnly;
        railButtons.add(penBtn);
        railButtons.add(new RailButton("bplus", "SIZE+", "Increase Brush Size (+)\nMake active brush larger", AsepritePixelIcons.ICON_BRUSH_PLUS, false, 1));
        railButtons.add(new RailButton("bminus", "SIZE-", "Decrease Brush Size (-)\nMake active brush smaller", AsepritePixelIcons.ICON_BRUSH_MINUS, false, 1));
        railButtons.add(new RailButton("fliph", "FLIP", "Flip Horizontal (Shift+H)\nMirror selection or active cel", AsepritePixelIcons.ICON_FLIP_H, false, 1));
        railButtons.add(new RailButton("desel", "DESEL", "Deselect (Ctrl+D)\nClear active selection marquee", AsepritePixelIcons.ICON_DESELECT, false, 1));
        railButtons.add(new RailButton("grid", "GRID", "Toggle Grid (Ctrl+')\nShow or hide pixel grid overlay", AsepritePixelIcons.ICON_GRID, false, 1));

        // Zone 2 (Bottom): Workspace, Mod Menu & PC Mode
        railButtons.add(new RailButton("timeline", "TIME", "Timeline (Tab)\nShow or hide animation timeline", AsepritePixelIcons.ICON_TIMELINE, false, 2));
        railButtons.add(new RailButton("kb", "KB", "On-Screen Keyboard\nToggle soft keyboard for text input", AsepritePixelIcons.ICON_KEYBOARD, false, 2));
        railButtons.add(new RailButton("modmenu", "MOD", "Tablet Mod Menu\nPalm rejection, gestures & stylus buttons", AsepritePixelIcons.ICON_MOD_MENU, true, 2));
        railButtons.add(new RailButton("mode", "PC", "PC Mode\nHide rail for full-screen desktop layout", AsepritePixelIcons.ICON_PC_MODE, false, 2));

        // Mod Menu items (drawn in pixel-art panel beside rail)
        modMenuButtons.add(new RailButton("mod_pen", "", "", null, true, 3));
        modMenuButtons.add(new RailButton("mod_palm", "", "", null, true, 3));
        modMenuButtons.add(new RailButton("mod_gest", "", "", null, true, 3));
        modMenuButtons.add(new RailButton("mod_btn1", "", "", null, false, 3));
        modMenuButtons.add(new RailButton("mod_btn2", "", "", null, false, 3));
        modMenuButtons.add(new RailButton("mod_save", "SAVE", "", null, false, 3));
        modMenuButtons.add(new RailButton("mod_prev", "PREVIEW", "", null, false, 3));
        modMenuButtons.add(new RailButton("mod_flipv", "FLIP V", "", null, false, 3));
        modMenuButtons.add(new RailButton("mod_close", "CLOSE", "", null, false, 3));

        setFocusable(false);
    }

    private static int clampAction(int idx) {
        if (idx < 0 || idx >= STYLUS_ACTION_NAMES.length) {
            return 0;
        }
        return idx;
    }

    public int getRailWidthPx() {
        return railWidthPx;
    }

    public int getPopupWidthPx() {
        if (!tabletMode) {
            return chipSizePx;
        }
        if (modMenuOpen) {
            return railWidthPx + modPanelWidthPx + pixelUnit * 3;
        }
        if (tooltipButton != null) {
            return railWidthPx + tooltipMaxWidthPx + pixelUnit * 4;
        }
        return railWidthPx;
    }

    public int getChipSizePx() {
        return chipSizePx;
    }

    public int getReservedLeftInsetPx() {
        return tabletMode ? railWidthPx : 0;
    }

    public boolean isTabletMode() {
        return tabletMode;
    }

    public void setDarkMode(boolean dark) {
        AsepritePixelTheme next = dark ? AsepritePixelTheme.DARK : AsepritePixelTheme.LIGHT;
        if (next != theme) {
            theme = next;
            invalidate();
        }
    }

    public void onStylusTestEvent(String label) {
        if (label == null || label.isEmpty()) {
            return;
        }
        lastStylusTestEvent = label;
        if (modMenuOpen) {
            invalidate();
        }
    }

    public void setTabletMode(boolean enabled, boolean notify) {
        if (tabletMode == enabled) {
            return;
        }
        tabletMode = enabled;
        modMenuOpen = false;
        clearTooltip();
        RailButton mm = findButton("modmenu");
        if (mm != null) {
            mm.active = false;
        }
        if (!tabletMode) {
            clearModifiers();
        }
        invalidate();
        if (notify && listener != null) {
            listener.onModeChanged(tabletMode);
        }
    }

    private void clearTooltip() {
        handler.removeCallbacks(showTooltipTask);
        hoveredButton = null;
        if (tooltipButton != null) {
            tooltipButton = null;
            if (listener != null) {
                listener.onOverlayWidthChanged();
            }
            invalidate();
        }
    }

    private void clearModifiers() {
        boolean hadSpace = false;
        for (RailButton b : railButtons) {
            if ("shift".equals(b.id) || "alt".equals(b.id) || "ctrl".equals(b.id)) {
                b.active = false;
            } else if ("hand".equals(b.id) && b.active) {
                b.active = false;
                hadSpace = true;
            }
        }
        if (listener != null) {
            listener.onStickyModifiersChanged(0);
            if (hadSpace) {
                listener.onSpaceHoldChanged(false);
            }
        }
    }

    private RailButton findButton(String id) {
        for (RailButton b : railButtons) {
            if (id.equals(b.id)) return b;
        }
        for (RailButton b : modMenuButtons) {
            if (id.equals(b.id)) return b;
        }
        return null;
    }

    private int computeStickyMeta() {
        int meta = 0;
        RailButton s = findButton("shift");
        RailButton a = findButton("alt");
        RailButton c = findButton("ctrl");
        if (s != null && s.active) meta |= KeyEvent.META_SHIFT_ON | KeyEvent.META_SHIFT_LEFT_ON;
        if (a != null && a.active) meta |= KeyEvent.META_ALT_ON | KeyEvent.META_ALT_LEFT_ON;
        if (c != null && c.active) meta |= KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON;
        return meta;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        layoutButtons(h);
    }

    private void layoutButtons(int h) {
        if (h <= 0 || !tabletMode) {
            return;
        }
        int px = pixelUnit;
        int padX = px * 2;
        int btnW = railWidthPx - padX * 2 - px;

        // Fill the entire rail height cleanly in 3 evenly-balanced studio zones
        // (top, middle, bottom) with subtle dividers and zero awkward dead voids.
        int topMargin = px * 5;
        int bottomMargin = px * 5;
        int count = railButtons.size(); // 16 icons
        int usableH = Math.max(count * 32, h - topMargin - bottomMargin);
        int gap = px * 2;
        int dividerExtra = px * 6;
        int maxBtnH = (usableH - (count - 1) * gap - dividerExtra * 2) / count;
        int btnH = Math.min(btnW, Math.max(px * 8, maxBtnH));

        int z0Count = 6;
        int z1Count = 6;
        int z2Count = 4;
        int z0H = z0Count * btnH + (z0Count - 1) * gap;
        int z1H = z1Count * btnH + (z1Count - 1) * gap;
        int z2H = z2Count * btnH + (z2Count - 1) * gap;

        int z0Top = topMargin;
        int z2Top = h - bottomMargin - z2H;
        int midAvailTop = z0Top + z0H;
        int midAvailBot = z2Top;
        int z1Top = midAvailTop + Math.max(dividerExtra, (midAvailBot - midAvailTop - z1H) / 2);

        dividerY[0] = (z0Top + z0H + z1Top) / 2;
        dividerY[1] = (z1Top + z1H + z2Top) / 2;

        int y0 = z0Top;
        int y1 = z1Top;
        int y2 = z2Top;
        for (RailButton b : railButtons) {
            if (b.zone == 0) {
                b.bounds.set(padX, y0, padX + btnW, y0 + btnH);
                y0 += btnH + gap;
            } else if (b.zone == 1) {
                b.bounds.set(padX, y1, padX + btnW, y1 + btnH);
                y1 += btnH + gap;
            } else {
                b.bounds.set(padX, y2, padX + btnW, y2 + btnH);
                y2 += btnH + gap;
            }
        }

        // Layout Aseprite-styled Tablet Mod Menu panel anchored cleanly next to the rail
        int mPad = px * 4;
        int mGap = px * 2;
        int headerH = px * 9;
        int rowH = Math.round(btnH * 0.86f);
        int testerH = Math.round(btnH * 1.05f);
        // 5 full-width setting rows + 1 3-button quick row + tester box + close button
        int panelH = mPad * 2 + headerH + mGap
                + 5 * (rowH + mGap)
                + (rowH + mGap)
                + (testerH + mGap)
                + rowH;
        int pLeft = railWidthPx + px;
        int pRight = pLeft + modPanelWidthPx;
        int pBottom = h - bottomMargin;
        int pTop = Math.max(topMargin, pBottom - panelH);
        modPanel.set(pLeft, pTop, pRight, pTop + panelH);

        int my = pTop + mPad + headerH + mGap;
        int innerL = pLeft + mPad;
        int innerR = pRight - mPad;
        int innerW = innerR - innerL;

        // 5 full-width setting rows
        for (int i = 0; i < 5; i++) {
            modMenuButtons.get(i).bounds.set(innerL, my, innerR, my + rowH);
            my += rowH + mGap;
        }
        // Quick actions 3-column row: SAVE | PREVIEW | FLIP V
        int colW = (innerW - mGap * 2) / 3;
        modMenuButtons.get(5).bounds.set(innerL, my, innerL + colW, my + rowH);
        modMenuButtons.get(6).bounds.set(innerL + colW + mGap, my, innerL + colW * 2 + mGap, my + rowH);
        modMenuButtons.get(7).bounds.set(innerL + colW * 2 + mGap * 2, my, innerR, my + rowH);
        my += rowH + mGap;

        // Live Stylus Button Tester readout box
        testerBox.set(innerL, my, innerR, my + testerH);
        my += testerH + mGap;

        // Close button
        modMenuButtons.get(8).bounds.set(innerL, my, innerR, my + rowH);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        int w = getWidth();
        int h = getHeight();
        if (w <= 0 || h <= 0) {
            return;
        }
        int px = pixelUnit;
        drawPaint.setAntiAlias(false);

        if (!tabletMode) {
            AsepritePixelTheme.drawPixelButton(
                    canvas, drawPaint, theme,
                    px, px, w - px, h - px,
                    px, false, pcChipPressed);
            AsepritePixelIcons.drawIcon(
                    canvas, drawPaint, AsepritePixelIcons.ICON_RAIL,
                    w / 2, h / 2 + (pcChipPressed ? px / 2 : 0),
                    Math.max(2, iconScalePx - 1), theme.textNormal);
            return;
        }

        if (railButtons.get(0).bounds.isEmpty()) {
            layoutButtons(h);
        }

        // Left rail background strip (exact Aseprite chrome)
        drawPaint.setStyle(Paint.Style.FILL);
        drawPaint.setColor(theme.barBg);
        canvas.drawRect(0, 0, railWidthPx, h, drawPaint);

        // Crisp right border separating rail from Aseprite
        drawPaint.setColor(theme.borderOuter);
        canvas.drawRect(railWidthPx - px, 0, railWidthPx, h, drawPaint);

        // Subtle pixel dividers between the 3 zones
        for (int dy : dividerY) {
            drawPaint.setColor(theme.btnShadow);
            canvas.drawRect(px * 3, dy, railWidthPx - px * 4, dy + px, drawPaint);
            drawPaint.setColor(theme.btnHighlight);
            canvas.drawRect(px * 3, dy + px, railWidthPx - px * 4, dy + px * 2, drawPaint);
        }

        for (RailButton b : railButtons) {
            AsepritePixelTheme.drawPixelButton(
                    canvas, drawPaint, theme,
                    b.bounds.left, b.bounds.top, b.bounds.right, b.bounds.bottom,
                    px, b.active, b.pressed);

            int fg = b.active ? theme.textActive : theme.textNormal;
            AsepritePixelIcons.drawIcon(
                    canvas, drawPaint, b.icon,
                    b.bounds.centerX(),
                    b.bounds.centerY() + (b.pressed ? px / 2 : 0),
                    iconScalePx,
                    fg);

            if (b.isToggle && b.active && !"modmenu".equals(b.id)) {
                drawPaint.setColor(theme.isDark ? theme.borderOuter : theme.accentDot);
                int pip = px * 2;
                canvas.drawRect(
                        b.bounds.right - px * 2 - pip, b.bounds.top + px * 2,
                        b.bounds.right - px * 2, b.bounds.top + px * 2 + pip,
                        drawPaint);
            }
        }

        // 1.0-second stylus-hover Aseprite pixel-art tooltip bubble
        if (tooltipButton != null && !modMenuOpen) {
            drawPixelTooltip(canvas, tooltipButton, px);
        }

        // Aseprite-styled Tablet Mod Menu
        if (modMenuOpen) {
            drawModMenu(canvas, px);
        }
    }

    private void drawPixelTooltip(Canvas canvas, RailButton b, int px) {
        String text = b.tooltip;
        if (text == null || text.isEmpty()) {
            return;
        }
        String[] lines = text.split("\n");
        int padX = px * 4;
        int padY = px * 3;
        int lineGap = px * 2;

        // Measure 2-line Aseprite TipWindow (title bold, description regular)
        tooltipTextPaint.setFakeBoldText(true);
        Paint.FontMetrics fm = tooltipTextPaint.getFontMetrics();
        int lineH = Math.round(fm.descent - fm.ascent);
        int maxW = 0;
        for (int i = 0; i < lines.length; i++) {
            tooltipTextPaint.setFakeBoldText(i == 0);
            int lw = Math.round(tooltipTextPaint.measureText(lines[i]));
            if (lw > maxW) maxW = lw;
        }

        int arrowW = px * 3;
        int left = railWidthPx + arrowW;
        int boxW = Math.min(tooltipMaxWidthPx - arrowW, maxW + padX * 2);
        int boxH = padY * 2 + lines.length * lineH + Math.max(0, lines.length - 1) * lineGap;
        int top = Math.max(px * 4, Math.min(getHeight() - boxH - px * 4, b.bounds.centerY() - boxH / 2));
        int right = left + boxW;
        int bottom = top + boxH;

        // Exact Aseprite TipWindow style: stepped 1px black border, #FFFF7D (Light) or
        // #4069C2 (Dark) fill, crisp inner highlight/shadow bevel, and pixel triangle arrow!
        drawPaint.setStyle(Paint.Style.FILL);
        drawPaint.setColor(0xFF000000);
        canvas.drawRect(left + px, top, right - px, top + px, drawPaint);       // top
        canvas.drawRect(left + px, bottom - px, right - px, bottom, drawPaint); // bottom
        canvas.drawRect(left, top + px, left + px, bottom - px, drawPaint);     // left
        canvas.drawRect(right - px, top + px, right, bottom - px, drawPaint);   // right

        int il = left + px;
        int it = top + px;
        int ir = right - px;
        int ib = bottom - px;
        drawPaint.setColor(theme.tooltipFace);
        canvas.drawRect(il, it, ir, ib, drawPaint);

        // Subtle inner Aseprite TipWindow bevel
        drawPaint.setColor(theme.tooltipHighlight);
        canvas.drawRect(il, it, ir, it + px, drawPaint);
        canvas.drawRect(il, it, il + px, ib, drawPaint);
        drawPaint.setColor(theme.tooltipShadow);
        canvas.drawRect(il, ib - px, ir, ib, drawPaint);
        canvas.drawRect(ir - px, it, ir, ib, drawPaint);

        // Stepped pixel-art pointer arrow pointing left at the hovered button
        int ny = Math.max(it + px * 3, Math.min(ib - px * 3, b.bounds.centerY()));
        drawPaint.setColor(0xFF000000);
        canvas.drawRect(left - px * 3, ny - px, left - px * 2, ny + px, drawPaint);
        canvas.drawRect(left - px * 2, ny - px * 2, left - px, ny + px * 2, drawPaint);
        canvas.drawRect(left - px, ny - px * 3, left, ny + px * 3, drawPaint);
        drawPaint.setColor(theme.tooltipFace);
        canvas.drawRect(left - px * 2, ny - px, left + px, ny + px, drawPaint);
        canvas.drawRect(left - px, ny - px * 2, left + px, ny + px * 2, drawPaint);

        tooltipTextPaint.setColor(theme.tooltipText);
        float y = top + padY - fm.ascent;
        for (int i = 0; i < lines.length; i++) {
            tooltipTextPaint.setFakeBoldText(i == 0);
            canvas.drawText(lines[i], left + padX, y, tooltipTextPaint);
            y += lineH + lineGap;
        }
        tooltipTextPaint.setFakeBoldText(true);
    }

    private void drawModMenu(Canvas canvas, int px) {
        // Outer pixel frame
        drawPaint.setStyle(Paint.Style.FILL);
        drawPaint.setColor(theme.borderOuter);
        canvas.drawRect(modPanel.left - px, modPanel.top - px,
                modPanel.right + px, modPanel.bottom + px, drawPaint);
        drawPaint.setColor(theme.barBg);
        canvas.drawRect(modPanel, drawPaint);
        drawPaint.setColor(theme.btnHighlight);
        canvas.drawRect(modPanel.left, modPanel.top, modPanel.right, modPanel.top + px, drawPaint);

        // Title bar
        float titleOff = -(textPaint.descent() + textPaint.ascent()) * 0.5f;
        textPaint.setColor(theme.isDark ? theme.btnActiveFace : theme.textNormal);
        canvas.drawText(
                "TABLET MOD MENU",
                modPanel.exactCenterX(),
                modPanel.top + px * 8 + titleOff,
                textPaint);

        RailButton penRail = findButton("pen");
        boolean penOn = penRail != null && penRail.active;

        String[] dynamicLabels = {
                "PEN ONLY DRAW: " + (penOn ? "ON" : "OFF"),
                "PALM REJECT (HOVER+TOUCH): " + (palmRejectEnabled ? "ON" : "OFF"),
                "2F UNDO / 3F REDO: " + (multiFingerUndoEnabled ? "ON" : "OFF"),
                "STYLUS 1 / HAPTIC: " + STYLUS_ACTION_NAMES[stylusPrimaryAction],
                "STYLUS 2 (BACK): " + STYLUS_ACTION_NAMES[stylusSecondaryAction],
                "SAVE",
                "PREVIEW",
                "FLIP V",
                "CLOSE"
        };
        boolean[] activeStates = {
                penOn,
                palmRejectEnabled,
                multiFingerUndoEnabled,
                false,
                false,
                false,
                false,
                false,
                false
        };

        float smallOff = -(smallTextPaint.descent() + smallTextPaint.ascent()) * 0.5f;
        for (int i = 0; i < modMenuButtons.size(); i++) {
            RailButton b = modMenuButtons.get(i);
            boolean act = activeStates[i];
            AsepritePixelTheme.drawPixelButton(
                    canvas, drawPaint, theme,
                    b.bounds.left, b.bounds.top, b.bounds.right, b.bounds.bottom,
                    px, act, b.pressed);
            smallTextPaint.setColor(act ? theme.textActive : theme.textNormal);
            canvas.drawText(
                    dynamicLabels[i],
                    b.bounds.exactCenterX(),
                    b.bounds.exactCenterY() + smallOff + (b.pressed ? px * 0.5f : 0f),
                    smallTextPaint);
        }

        // Live Stylus Button Tester readout box
        drawPaint.setColor(theme.borderOuter);
        canvas.drawRect(testerBox.left - px, testerBox.top - px,
                testerBox.right + px, testerBox.bottom + px, drawPaint);
        drawPaint.setColor(theme.isDark ? 0xFF15161A : 0xFFEDE8DF);
        canvas.drawRect(testerBox, drawPaint);

        smallTextPaint.setColor(theme.isDark ? 0xFF9EA4B0 : 0xFF5A5248);
        canvas.drawText(
                "STYLUS TESTER (LIVE)",
                testerBox.exactCenterX(),
                testerBox.top + testerBox.height() * 0.32f + smallOff,
                smallTextPaint);
        smallTextPaint.setColor(theme.isDark ? theme.btnActiveFace : theme.textNormal);
        canvas.drawText(
                lastStylusTestEvent,
                testerBox.exactCenterX(),
                testerBox.top + testerBox.height() * 0.72f + smallOff,
                smallTextPaint);
    }

    @Override
    public boolean onHoverEvent(MotionEvent event) {
        if (!tabletMode || modMenuOpen) {
            clearTooltip();
            return super.onHoverEvent(event);
        }
        int action = event.getActionMasked();
        int x = Math.round(event.getX());
        int y = Math.round(event.getY());
        if (action == MotionEvent.ACTION_HOVER_EXIT) {
            clearTooltip();
            return true;
        }
        if (action == MotionEvent.ACTION_HOVER_ENTER || action == MotionEvent.ACTION_HOVER_MOVE) {
            RailButton hit = (x < railWidthPx) ? hitTestRail(x, y) : null;
            if (hit != hoveredButton) {
                handler.removeCallbacks(showTooltipTask);
                hoveredButton = hit;
                if (tooltipButton != null && tooltipButton != hit) {
                    tooltipButton = null;
                    if (listener != null) {
                        listener.onOverlayWidthChanged();
                    }
                    invalidate();
                }
                if (hoveredButton != null) {
                    handler.postDelayed(showTooltipTask, HOVER_TOOLTIP_DELAY_MS);
                }
            }
            return true;
        }
        return super.onHoverEvent(event);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        // Palm rejection on the rail: if stylus is touching/hovering on canvas,
        // reject accidental finger/palm touches on the rail!
        if (palmRejectEnabled
                && event.getPointerCount() > 0
                && event.getToolType(0) == MotionEvent.TOOL_TYPE_FINGER
                && listener != null
                && listener.isStylusInProximity()) {
            return true;
        }

        clearTooltip();

        int x = Math.round(event.getX());
        int y = Math.round(event.getY());
        int action = event.getActionMasked();

        if (!tabletMode) {
            if (action == MotionEvent.ACTION_DOWN) {
                pcChipPressed = true;
                invalidate();
                return true;
            }
            if (action == MotionEvent.ACTION_MOVE) {
                boolean inside = x >= 0 && x <= getWidth() && y >= 0 && y <= getHeight();
                if (pcChipPressed != inside) {
                    pcChipPressed = inside;
                    invalidate();
                }
                return true;
            }
            if (action == MotionEvent.ACTION_UP) {
                boolean inside = x >= 0 && x <= getWidth() && y >= 0 && y <= getHeight();
                pcChipPressed = false;
                if (inside) {
                    setTabletMode(true, true);
                } else {
                    invalidate();
                }
                return true;
            }
            if (action == MotionEvent.ACTION_CANCEL) {
                pcChipPressed = false;
                invalidate();
                return true;
            }
            return true;
        }

        if (action == MotionEvent.ACTION_DOWN) {
            activePointerBtn = hitTestAll(x, y);
            if (activePointerBtn != null) {
                activePointerBtn.pressed = true;
                invalidate();
                return true;
            }
            if (modMenuOpen && x >= railWidthPx && !modPanel.contains(x, y)) {
                setModMenuOpen(false);
                return true;
            }
            return x < railWidthPx;
        }

        if (activePointerBtn == null) {
            return x < railWidthPx;
        }

        if (action == MotionEvent.ACTION_MOVE) {
            boolean inside = activePointerBtn.bounds.contains(x, y);
            if (activePointerBtn.pressed != inside) {
                activePointerBtn.pressed = inside;
                invalidate();
            }
            return true;
        }

        if (action == MotionEvent.ACTION_UP) {
            RailButton btn = activePointerBtn;
            activePointerBtn = null;
            boolean inside = btn.bounds.contains(x, y);
            btn.pressed = false;
            if (inside) {
                triggerButton(btn);
            }
            invalidate();
            return true;
        }

        if (action == MotionEvent.ACTION_CANCEL) {
            activePointerBtn.pressed = false;
            activePointerBtn = null;
            invalidate();
            return true;
        }

        return true;
    }

    private void setModMenuOpen(boolean open) {
        if (modMenuOpen == open) {
            return;
        }
        modMenuOpen = open;
        clearTooltip();
        RailButton mm = findButton("modmenu");
        if (mm != null) {
            mm.active = modMenuOpen;
        }
        invalidate();
        if (listener != null) {
            listener.onOverlayWidthChanged();
        }
    }

    private RailButton hitTestRail(int x, int y) {
        for (RailButton b : railButtons) {
            if (b.bounds.contains(x, y)) return b;
        }
        return null;
    }

    private RailButton hitTestAll(int x, int y) {
        RailButton hit = hitTestRail(x, y);
        if (hit != null) return hit;
        if (modMenuOpen) {
            for (RailButton b : modMenuButtons) {
                if (b.bounds.contains(x, y)) return b;
            }
        }
        return null;
    }

    private void triggerButton(RailButton btn) {
        if (listener == null) {
            return;
        }
        switch (btn.id) {
            case "undo":
                listener.onShortcut(KeyEvent.KEYCODE_Z, KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON);
                break;
            case "redo":
                listener.onShortcut(KeyEvent.KEYCODE_Y, KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON);
                break;
            case "shift":
            case "alt":
            case "ctrl":
                btn.active = !btn.active;
                listener.onStickyModifiersChanged(computeStickyMeta());
                break;
            case "hand":
                btn.active = !btn.active;
                listener.onSpaceHoldChanged(btn.active);
                break;
            case "pen":
            case "mod_pen": {
                RailButton penBtn = findButton("pen");
                if (penBtn != null) {
                    penBtn.active = !penBtn.active;
                    listener.onStylusOnlyChanged(penBtn.active);
                }
                break;
            }
            case "bplus":
                listener.onShortcut(KeyEvent.KEYCODE_NUMPAD_ADD, 0);
                break;
            case "bminus":
                listener.onShortcut(KeyEvent.KEYCODE_NUMPAD_SUBTRACT, 0);
                break;
            case "fliph":
                listener.onShortcut(KeyEvent.KEYCODE_H, KeyEvent.META_SHIFT_ON | KeyEvent.META_SHIFT_LEFT_ON);
                break;
            case "desel":
                listener.onShortcut(KeyEvent.KEYCODE_D, KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON);
                break;
            case "grid":
                listener.onShortcut(KeyEvent.KEYCODE_APOSTROPHE, KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON);
                break;
            case "timeline":
                listener.onShortcut(KeyEvent.KEYCODE_TAB, 0);
                break;
            case "kb":
                listener.onToggleKeyboard();
                break;
            case "modmenu":
                setModMenuOpen(!modMenuOpen);
                break;
            case "mode":
                setTabletMode(false, true);
                break;
            case "mod_palm":
                palmRejectEnabled = !palmRejectEnabled;
                listener.onPalmRejectChanged(palmRejectEnabled);
                break;
            case "mod_gest":
                multiFingerUndoEnabled = !multiFingerUndoEnabled;
                listener.onMultiFingerUndoChanged(multiFingerUndoEnabled);
                break;
            case "mod_btn1":
                stylusPrimaryAction = (stylusPrimaryAction + 1) % STYLUS_ACTION_NAMES.length;
                listener.onStylusButtonsChanged(stylusPrimaryAction, stylusSecondaryAction);
                break;
            case "mod_btn2":
                stylusSecondaryAction = (stylusSecondaryAction + 1) % STYLUS_ACTION_NAMES.length;
                listener.onStylusButtonsChanged(stylusPrimaryAction, stylusSecondaryAction);
                break;
            case "mod_save":
                listener.onShortcut(KeyEvent.KEYCODE_S, KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON);
                setModMenuOpen(false);
                break;
            case "mod_prev":
                listener.onShortcut(KeyEvent.KEYCODE_F7, 0);
                setModMenuOpen(false);
                break;
            case "mod_flipv":
                listener.onShortcut(KeyEvent.KEYCODE_V, KeyEvent.META_SHIFT_ON | KeyEvent.META_SHIFT_LEFT_ON);
                setModMenuOpen(false);
                break;
            case "mod_close":
                setModMenuOpen(false);
                break;
            default:
                break;
        }
    }
}
