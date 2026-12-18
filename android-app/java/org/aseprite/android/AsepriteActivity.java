package org.aseprite.android;

import android.app.NativeActivity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.res.Configuration;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.text.InputType;
import android.view.DragAndDropPermissions;
import android.view.DragEvent;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.webkit.MimeTypeMap;
import android.widget.FrameLayout;
import android.widget.PopupWindow;

/**
 * Thin NativeActivity subclass. All application logic is native
 * (libaseprite.so, see laf-android/os/android/app_glue.cpp); this
 * class adds what has no NDK equivalent:
 *   - Keeping the screen on while drawing
 *   - One-time opt-in All-files-access prompt for shared storage
 *   - Android InputConnection bridge (ImeInputView) for Gboard + hardware keyboards
 *   - Authentic Aseprite-styled Tablet Mode dock / PC Mode switcher (TabletDockView)
 *     that automatically syncs with Aseprite's Light & Dark themes
 */
public class AsepriteActivity extends NativeActivity implements TabletDockView.Listener {

    private static native void nativeOnTextCommit(String text);
    private static native void nativeOnDeleteBackward(int count);
    private static native void nativeOnImeKey(int action, int keyCode, int unicodeChar, int metaState);
    private static native void nativeSetLeftInset(int insetPx);
    private static native void nativeSetStylusOnlyDraw(boolean enabled);
    private static native void nativeSetPalmRejectOnHover(boolean enabled);
    private static native void nativeSetMultiFingerUndo(boolean enabled);
    private static native void nativeSetStylusButtonActions(int primaryAction, int secondaryAction);
    private static native boolean nativeIsStylusInProximity();
    private static native void nativeSetStickyModifiers(int metaState);
    private static native void nativeSendShortcut(int keyCode, int metaState);
    private static native void nativeOnDropFiles(String[] paths);

    private static final String PREFS_NAME = "aseprite-android";
    private static final String KEY_TABLET_MODE = "tabletMode";
    private static final String KEY_STYLUS_ONLY = "stylusOnlyDraw";
    private static final String KEY_PALM_REJECT = "palmRejectOnHover";
    private static final String KEY_MULTI_FINGER_UNDO = "multiFingerUndo";
    private static final String KEY_STYLUS_BTN1 = "stylusPrimaryAction";
    private static final String KEY_STYLUS_BTN2 = "stylusSecondaryAction";
    private static final String KEY_APPLIED_TOOLTIP_DELAY = "appliedTooltipDelay1000";

    private ImeInputView imeView;
    private TabletDockView dockView;
    private PopupWindow dockPopup;
    private boolean lastRequestedVisible = false;
    private boolean imeCurrentlyVisible = false;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private final Runnable themeSyncTask = new Runnable() {
        @Override
        public void run() {
            if (dockView != null) {
                dockView.setDarkMode(AsepritePixelTheme.detectDarkMode(getExternalFilesDir(null)));
            }
            mainHandler.postDelayed(this, 1200);
        }
    };

    /**
     * Invisible 1x1 text-editor view that owns IME focus when Aseprite
     * activates a text field (filename, path, layer name, hex color, etc.)
     * without intercepting any touch or stylus events.
     */
    private static final class ImeInputView extends View {
        ImeInputView(Context context) {
            super(context);
            setFocusable(true);
            setFocusableInTouchMode(true);
            setClickable(false);
            setLongClickable(false);
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            return false;
        }

        private static boolean isSystemKey(int keyCode) {
            return keyCode == KeyEvent.KEYCODE_BACK
                    || keyCode == KeyEvent.KEYCODE_VOLUME_UP
                    || keyCode == KeyEvent.KEYCODE_VOLUME_DOWN
                    || keyCode == KeyEvent.KEYCODE_VOLUME_MUTE
                    || keyCode == KeyEvent.KEYCODE_HOME
                    || keyCode == KeyEvent.KEYCODE_APP_SWITCH;
        }

        @Override
        public boolean onKeyDown(int keyCode, KeyEvent event) {
            if (isSystemKey(keyCode) || event == null) {
                return super.onKeyDown(keyCode, event);
            }
            nativeOnImeKey(KeyEvent.ACTION_DOWN, keyCode, event.getUnicodeChar(), event.getMetaState());
            return true;
        }

        @Override
        public boolean onKeyUp(int keyCode, KeyEvent event) {
            if (isSystemKey(keyCode) || event == null) {
                return super.onKeyUp(keyCode, event);
            }
            nativeOnImeKey(KeyEvent.ACTION_UP, keyCode, event.getUnicodeChar(), event.getMetaState());
            return true;
        }

        @Override
        public boolean onCheckIsTextEditor() {
            return true;
        }

        @Override
        public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
            outAttrs.inputType = InputType.TYPE_CLASS_TEXT
                    | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
            outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN
                    | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                    | EditorInfo.IME_ACTION_DONE;
            return new BaseInputConnection(this, false) {
                @Override
                public boolean commitText(CharSequence text, int newCursorPosition) {
                    if (text != null && text.length() > 0) {
                        nativeOnTextCommit(text.toString());
                    }
                    return true;
                }

                @Override
                public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                    if (beforeLength > 0) {
                        nativeOnDeleteBackward(beforeLength);
                    }
                    return true;
                }

                @Override
                public boolean sendKeyEvent(KeyEvent event) {
                    if (event != null) {
                        int action = event.getAction();
                        if (action == KeyEvent.ACTION_DOWN || action == KeyEvent.ACTION_UP) {
                            nativeOnImeKey(
                                    action,
                                    event.getKeyCode(),
                                    event.getUnicodeChar(),
                                    event.getMetaState());
                        }
                    }
                    return true;
                }

                @Override
                public boolean performEditorAction(int actionCode) {
                    nativeOnImeKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER, '\n', 0);
                    nativeOnImeKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER, 0, 0);
                    return true;
                }
            };
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        boolean tabletMode = prefs.getBoolean(KEY_TABLET_MODE, true);
        boolean stylusOnly = prefs.getBoolean(KEY_STYLUS_ONLY, false);
        boolean palmReject = prefs.getBoolean(KEY_PALM_REJECT, true);
        boolean multiFingerUndo = prefs.getBoolean(KEY_MULTI_FINGER_UNDO, true);
        int stylusBtn1 = prefs.getInt(KEY_STYLUS_BTN1, 0);
        int stylusBtn2 = prefs.getInt(KEY_STYLUS_BTN2, 1);

        ensureRightToolbarTooltipDelay();

        imeView = new ImeInputView(this);
        addContentView(imeView, new FrameLayout.LayoutParams(1, 1));

        dockView = new TabletDockView(
                this, this, tabletMode, stylusOnly,
                palmReject, multiFingerUndo, stylusBtn1, stylusBtn2);
        dockView.setDarkMode(AsepritePixelTheme.detectDarkMode(getExternalFilesDir(null)));

        // Sync initial Tablet Mode left inset & Mod Menu settings to native side.
        nativeSetLeftInset(dockView.getReservedLeftInsetPx());
        nativeSetStylusOnlyDraw(stylusOnly);
        nativeSetPalmRejectOnHover(palmReject);
        nativeSetMultiFingerUndo(multiFingerUndo);
        nativeSetStylusButtonActions(stylusBtn1, stylusBtn2);
        nativeSetStickyModifiers(0);

        // Show dock in a PopupWindow once the Activity window token is ready
        // so it renders cleanly ABOVE NativeActivity's ANativeWindow surface.
        final View decor = getWindow().getDecorView();
        decor.post(new Runnable() {
            @Override
            public void run() {
                showOrUpdateDockPopup();
            }
        });
        // Re-anchor cleanly on rotation, split-screen, or Samsung DeX window resizes.
        decor.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
            private int lastW = 0;
            private int lastH = 0;

            @Override
            public void onLayoutChange(
                    View v, int left, int top, int right, int bottom,
                    int oldLeft, int oldTop, int oldRight, int oldBottom) {
                int nw = right - left;
                int nh = bottom - top;
                if (nw > 0 && nh > 0 && (nw != lastW || nh != lastH)) {
                    lastW = nw;
                    lastH = nh;
                    decor.post(new Runnable() {
                        @Override
                        public void run() {
                            showOrUpdateDockPopup();
                        }
                    });
                }
            }
        });

        // Track real IME visibility via WindowInsets (API 30+) so the rail
        // automatically hides behind/away from both docked AND floating keyboards,
        // even if the user manually dismisses Gboard with the keyboard's down arrow.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            decor.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
                @Override
                public android.view.WindowInsets onApplyWindowInsets(View v, android.view.WindowInsets insets) {
                    boolean imeVis = insets.isVisible(android.view.WindowInsets.Type.ime());
                    if (imeVis != imeCurrentlyVisible) {
                        imeCurrentlyVisible = imeVis;
                        if (!imeVis) {
                            lastRequestedVisible = false;
                        }
                        showOrUpdateDockPopup();
                    }
                    return v.onApplyWindowInsets(insets);
                }
            });
        }

        requestAllFilesAccessOnce();
        ensureSharedAsepriteDir();
        installDragAndDropListener(decor);
        handleIncomingIntent(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleIncomingIntent(intent);
    }

    /**
     * Enables dragging images/files from Android Gallery, Photos, Files, or Chrome
     * (in split-screen or floating windows) directly onto Aseprite's canvas.
     */
    private void installDragAndDropListener(View target) {
        if (target == null) {
            return;
        }
        target.setOnDragListener(new View.OnDragListener() {
            @Override
            public boolean onDrag(View v, DragEvent event) {
                switch (event.getAction()) {
                    case DragEvent.ACTION_DRAG_STARTED:
                    case DragEvent.ACTION_DRAG_ENTERED:
                    case DragEvent.ACTION_DRAG_LOCATION:
                    case DragEvent.ACTION_DRAG_EXITED:
                    case DragEvent.ACTION_DRAG_ENDED:
                        return true;
                    case DragEvent.ACTION_DROP: {
                        ClipData clip = event.getClipData();
                        if (clip == null || clip.getItemCount() == 0) {
                            return false;
                        }
                        DragAndDropPermissions perms = null;
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                            perms = requestDragAndDropPermissions(event);
                        }
                        try {
                            java.util.ArrayList<Uri> uris = new java.util.ArrayList<>();
                            for (int i = 0; i < clip.getItemCount(); i++) {
                                Uri u = clip.getItemAt(i).getUri();
                                if (u != null) {
                                    uris.add(u);
                                }
                            }
                            if (!uris.isEmpty()) {
                                importUrisAndDrop(uris);
                                return true;
                            }
                        } finally {
                            if (perms != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                                perms.release();
                            }
                        }
                        return false;
                    }
                    default:
                        return false;
                }
            }
        });
    }

    /** Handles "Share -> Aseprite" (ACTION_SEND / ACTION_SEND_MULTIPLE) from Gallery. */
    private void handleIncomingIntent(Intent intent) {
        if (intent == null) {
            return;
        }
        String action = intent.getAction();
        java.util.ArrayList<Uri> uris = new java.util.ArrayList<>();
        if (Intent.ACTION_SEND.equals(action)) {
            Uri u = intent.getParcelableExtra(Intent.EXTRA_STREAM);
            if (u != null) {
                uris.add(u);
            }
        } else if (Intent.ACTION_SEND_MULTIPLE.equals(action)) {
            java.util.ArrayList<Uri> list = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
            if (list != null) {
                uris.addAll(list);
            }
        }
        if (!uris.isEmpty()) {
            final java.util.ArrayList<Uri> toImport = uris;
            mainHandler.postDelayed(new Runnable() {
                @Override
                public void run() {
                    importUrisAndDrop(toImport);
                }
            }, 400);
        }
    }

    private void importUrisAndDrop(java.util.List<Uri> uris) {
        java.io.File outDir;
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R || Environment.isExternalStorageManager()) {
            outDir = new java.io.File(Environment.getExternalStorageDirectory(), "Aseprite/Imported");
        } else {
            outDir = new java.io.File(getExternalFilesDir(null), ".tmp/dropped");
        }
        if (!outDir.exists()) {
            outDir.mkdirs();
        }
        java.util.ArrayList<String> localPaths = new java.util.ArrayList<>();
        for (Uri uri : uris) {
            String copied = copyContentUriToFile(uri, outDir);
            if (copied != null) {
                localPaths.add(copied);
            }
        }
        if (!localPaths.isEmpty()) {
            nativeOnDropFiles(localPaths.toArray(new String[0]));
        }
    }

    private String copyContentUriToFile(Uri uri, java.io.File outDir) {
        if (uri == null) {
            return null;
        }
        if ("file".equalsIgnoreCase(uri.getScheme()) && uri.getPath() != null) {
            return uri.getPath();
        }
        String displayName = null;
        Cursor cursor = null;
        try {
            cursor = getContentResolver().query(
                    uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null);
            if (cursor != null && cursor.moveToFirst()) {
                int idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) {
                    displayName = cursor.getString(idx);
                }
            }
        } catch (Exception ignored) {
        } finally {
            if (cursor != null) {
                cursor.close();
            }
        }
        if (displayName == null || displayName.trim().isEmpty()) {
            String mime = null;
            try {
                mime = getContentResolver().getType(uri);
            } catch (Exception ignored) {
            }
            String ext = (mime != null) ? MimeTypeMap.getSingleton().getExtensionFromMimeType(mime) : null;
            if (ext == null || ext.isEmpty()) {
                ext = "png";
            }
            displayName = "dropped_" + System.currentTimeMillis() + "." + ext;
        }
        // Sanitize filename
        displayName = displayName.replace('/', '_').replace('\\', '_');
        java.io.File dst = new java.io.File(outDir, displayName);
        java.io.InputStream in = null;
        java.io.OutputStream out = null;
        try {
            in = getContentResolver().openInputStream(uri);
            if (in == null) {
                return null;
            }
            out = new java.io.FileOutputStream(dst);
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
            out.flush();
            return dst.getAbsolutePath();
        } catch (Exception e) {
            return null;
        } finally {
            try {
                if (in != null) in.close();
            } catch (Exception ignored) {
            }
            try {
                if (out != null) out.close();
            } catch (Exception ignored) {
            }
        }
    }

    private void showOrUpdateDockPopup() {
        if (isFinishing() || isDestroyed() || dockView == null) {
            return;
        }
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor == null || decor.getWindowToken() == null) {
            return;
        }
        boolean isTablet = dockView.isTabletMode();
        int width = dockView.getPopupWidthPx();
        int height = isTablet ? ViewGroup.LayoutParams.MATCH_PARENT : dockView.getChipSizePx();
        int gravity = isTablet ? (Gravity.TOP | Gravity.START) : (Gravity.BOTTOM | Gravity.START);
        int xOff = isTablet ? 0 : 12;
        int yOff = isTablet ? 0 : 16;

        if (dockPopup != null && dockPopup.isShowing()) {
            dockPopup.dismiss();
        }
        // Never draw the rail popup on top of the on-screen keyboard (docked or floating).
        if (imeCurrentlyVisible || lastRequestedVisible) {
            return;
        }
        dockPopup = new PopupWindow(dockView, width, height, false);
        dockPopup.setInputMethodMode(PopupWindow.INPUT_METHOD_NEEDED);
        dockPopup.setClippingEnabled(false);
        dockPopup.setTouchable(true);
        dockPopup.setOutsideTouchable(false);
        dockPopup.setBackgroundDrawable(null);
        dockPopup.showAtLocation(decor, gravity, xOff, yOff);
    }

    @Override
    protected void onDestroy() {
        mainHandler.removeCallbacks(themeSyncTask);
        if (dockPopup != null && dockPopup.isShowing()) {
            try {
                dockPopup.dismiss();
            } catch (Exception ignored) {
            }
        }
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        ensureSharedAsepriteDir();
        mainHandler.removeCallbacks(themeSyncTask);
        mainHandler.post(themeSyncTask);
    }

    @Override
    protected void onPause() {
        mainHandler.removeCallbacks(themeSyncTask);
        super.onPause();
    }

    // ---- TabletDockView.Listener ----

    @Override
    public void onShortcut(int keyCode, int metaState) {
        nativeSendShortcut(keyCode, metaState);
    }

    @Override
    public void onStickyModifiersChanged(int metaState) {
        nativeSetStickyModifiers(metaState);
    }

    @Override
    public void onSpaceHoldChanged(boolean held) {
        nativeOnImeKey(
                held ? KeyEvent.ACTION_DOWN : KeyEvent.ACTION_UP,
                KeyEvent.KEYCODE_SPACE,
                held ? ' ' : 0,
                0);
    }

    @Override
    public void onStylusOnlyChanged(boolean enabled) {
        getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                .edit()
                .putBoolean(KEY_STYLUS_ONLY, enabled)
                .apply();
        nativeSetStylusOnlyDraw(enabled);
    }

    @Override
    public void onPalmRejectChanged(boolean enabled) {
        getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                .edit()
                .putBoolean(KEY_PALM_REJECT, enabled)
                .apply();
        nativeSetPalmRejectOnHover(enabled);
    }

    @Override
    public void onMultiFingerUndoChanged(boolean enabled) {
        getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                .edit()
                .putBoolean(KEY_MULTI_FINGER_UNDO, enabled)
                .apply();
        nativeSetMultiFingerUndo(enabled);
    }

    @Override
    public void onStylusButtonsChanged(int primaryAction, int secondaryAction) {
        getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                .edit()
                .putInt(KEY_STYLUS_BTN1, primaryAction)
                .putInt(KEY_STYLUS_BTN2, secondaryAction)
                .apply();
        nativeSetStylusButtonActions(primaryAction, secondaryAction);
    }

    @Override
    public boolean isStylusInProximity() {
        return nativeIsStylusInProximity();
    }

    @Override
    public void onToggleKeyboard() {
        postSoftKeyboardVisible(!lastRequestedVisible);
    }

    @Override
    public void onModeChanged(boolean tabletMode) {
        getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
                .edit()
                .putBoolean(KEY_TABLET_MODE, tabletMode)
                .apply();
        nativeSetLeftInset(dockView != null ? dockView.getReservedLeftInsetPx() : 0);
        showOrUpdateDockPopup();
    }

    @Override
    public void onOverlayWidthChanged() {
        if (dockPopup != null && dockPopup.isShowing() && dockView != null) {
            dockPopup.update(dockView.getPopupWidthPx(), ViewGroup.LayoutParams.MATCH_PARENT);
        }
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (event != null) {
            int kc = event.getKeyCode();
            if (kc >= 311 && kc <= 314) {
                int act = event.getAction();
                if (act == KeyEvent.ACTION_DOWN || act == KeyEvent.ACTION_UP) {
                    nativeOnImeKey(act, kc, 0, event.getMetaState());
                }
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    /**
     * Ensures Aseprite's right-side toolbar & UI tooltips wait 1.0 second of
     * stylus hover before appearing (experimental.tooltip_delay = 1000).
     */
    private void ensureRightToolbarTooltipDelay() {
        try {
            SharedPreferences prefs = getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            if (prefs.getBoolean(KEY_APPLIED_TOOLTIP_DELAY, false)) {
                return;
            }
            java.io.File filesDir = getExternalFilesDir(null);
            if (filesDir == null) return;
            java.io.File cfgDir = new java.io.File(filesDir, ".config/aseprite");
            if (!cfgDir.exists()) cfgDir.mkdirs();
            java.io.File ini = new java.io.File(cfgDir, "aseprite.ini");
            StringBuilder sb = new StringBuilder();
            boolean hasDelay = false;
            boolean inExperimental = false;
            boolean inserted = false;
            if (ini.isFile()) {
                java.io.BufferedReader br = new java.io.BufferedReader(new java.io.FileReader(ini));
                String line;
                while ((line = br.readLine()) != null) {
                    String trimmed = line.trim();
                    if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                        if (inExperimental && !hasDelay && !inserted) {
                            sb.append("tooltip_delay = 1000\n");
                            inserted = true;
                        }
                        inExperimental = trimmed.equalsIgnoreCase("[experimental]");
                        sb.append(line).append('\n');
                    } else if (inExperimental && trimmed.startsWith("tooltip_delay")) {
                        hasDelay = true;
                        sb.append("tooltip_delay = 1000\n");
                    } else {
                        sb.append(line).append('\n');
                    }
                }
                br.close();
            }
            if (!hasDelay && !inserted) {
                if (inExperimental) {
                    sb.append("tooltip_delay = 1000\n");
                } else {
                    sb.append("\n[experimental]\ntooltip_delay = 1000\n");
                }
            }
            java.io.FileWriter fw = new java.io.FileWriter(ini, false);
            fw.write(sb.toString());
            fw.close();
            prefs.edit().putBoolean(KEY_APPLIED_TOOLTIP_DELAY, true).apply();
        } catch (Exception ignored) {
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (getWindow() != null && getWindow().getDecorView() != null) {
            getWindow().getDecorView().post(new Runnable() {
                @Override
                public void run() {
                    showOrUpdateDockPopup();
                }
            });
        }
    }

    /**
     * Returns an install-unique stamp ("versionCode:lastUpdateTime") used by
     * native app_glue.cpp to auto-refresh extracted Aseprite data/ assets
     * whenever the user rebuilds or updates the APK.
     */
    public String getApkBuildStamp() {
        try {
            PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            if (pi != null) {
                long vc = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P)
                        ? pi.getLongVersionCode()
                        : pi.versionCode;
                return vc + ":" + pi.lastUpdateTime;
            }
        } catch (Exception ignored) {
        }
        return "";
    }

    /** Thread-safe Android system clipboard read called from native clip_android.cpp. */
    public String getClipboardTextFromNative() {
        final String[] holder = new String[] { "" };
        final java.util.concurrent.CountDownLatch latch = new java.util.concurrent.CountDownLatch(1);
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                    if (cm != null && cm.hasPrimaryClip()) {
                        ClipData clip = cm.getPrimaryClip();
                        if (clip != null && clip.getItemCount() > 0) {
                            CharSequence cs = clip.getItemAt(0).coerceToText(AsepriteActivity.this);
                            if (cs != null) {
                                holder[0] = cs.toString();
                            }
                        }
                    }
                } catch (Exception ignored) {
                } finally {
                    latch.countDown();
                }
            }
        });
        try {
            latch.await(250, java.util.concurrent.TimeUnit.MILLISECONDS);
        } catch (InterruptedException ignored) {
        }
        return holder[0];
    }

    /** Thread-safe Android system clipboard write called from native clip_android.cpp. */
    public void setClipboardTextFromNative(final String text) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                    if (cm != null) {
                        cm.setPrimaryClip(ClipData.newPlainText("Aseprite", text != null ? text : ""));
                    }
                } catch (Exception ignored) {
                }
            }
        });
    }

    /** Called from native code via JNI when a stylus button/haptic event is detected. */
    public void postStylusInputDetected(final String label) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (dockView != null) {
                    dockView.onStylusTestEvent(label);
                }
            }
        });
    }

    /**
     * Creates /storage/emulated/0/Aseprite once when All files access is
     * granted, leaving any existing Aseprite folder and files untouched.
     */
    private void ensureSharedAsepriteDir() {
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && !Environment.isExternalStorageManager()) {
                return;
            }
            java.io.File dir = new java.io.File(Environment.getExternalStorageDirectory(), "Aseprite");
            if (!dir.exists()) {
                dir.mkdirs();
            }
        } catch (Exception ignored) {
        }
    }

    /**
     * One-time opt-in prompt for "All files access" so Aseprite's built-in
     * file dialog can save/open anywhere on shared storage.
     */
    private void requestAllFilesAccessOnce() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            return;
        }
        try {
            if (Environment.isExternalStorageManager()) {
                return;
            }
            SharedPreferences prefs =
                    getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
            if (prefs.getBoolean("askedAllFilesAccess", false)) {
                return;
            }
            prefs.edit().putBoolean("askedAllFilesAccess", true).apply();
            Intent intent = new Intent(
                    Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName()));
            startActivity(intent);
        } catch (Exception e) {
            // Prompt is best-effort only; never block startup on it.
        }
    }

    /** Called from native code via JNI (app_glue.cpp). Posts to the UI thread. */
    public void postSoftKeyboardVisible(final boolean visible) {
        if (!visible && !lastRequestedVisible) {
            return;
        }
        lastRequestedVisible = visible;
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                applySoftKeyboardVisible(visible);
            }
        });
    }

    private void applySoftKeyboardVisible(boolean visible) {
        InputMethodManager imm =
                (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm == null || getWindow() == null || imeView == null) {
            return;
        }
        if (visible) {
            if (dockPopup != null && dockPopup.isShowing()) {
                dockPopup.dismiss();
            }
            imeView.requestFocus();
            imm.restartInput(imeView);
            if (!imm.showSoftInput(imeView, InputMethodManager.SHOW_IMPLICIT)) {
                imeView.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        if (lastRequestedVisible && imeView != null) {
                            imeView.requestFocus();
                            imm.showSoftInput(imeView, InputMethodManager.SHOW_IMPLICIT);
                        }
                    }
                }, 60);
            }
        } else {
            imm.hideSoftInputFromWindow(imeView.getWindowToken(), 0);
            imeView.clearFocus();
            imeCurrentlyVisible = false;
            showOrUpdateDockPopup();
        }
    }

    /** Called from native code via JNI (app_glue.cpp). Posts to the UI thread. */
    public void finishFromNative() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                finish();
            }
        });
    }
}
