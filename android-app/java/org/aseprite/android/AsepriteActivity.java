package org.aseprite.android;

import android.app.NativeActivity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;

/**
 * Thin NativeActivity subclass. All application logic is native
 * (libaseprite.so, see laf-android/os/android/app_glue.cpp); this
 * class only adds what has no NDK equivalent: keeping the screen on
 * while drawing, a one-time opt-in All-files-access prompt, and a
 * real Android InputConnection bridge so Gboard / soft keyboards
 * deliver committed text, backspace, and Enter directly to Aseprite.
 *
 * The native side runs on a worker thread, so every entry point it
 * calls here posts its work to the Android main thread.
 */
public class AsepriteActivity extends NativeActivity {

    private static native void nativeOnTextCommit(String text);
    private static native void nativeOnDeleteBackward(int count);
    private static native void nativeOnImeKey(int action, int keyCode, int unicodeChar, int metaState);

    private ImeInputView imeView;
    private boolean lastRequestedVisible = false;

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
        imeView = new ImeInputView(this);
        addContentView(imeView, new FrameLayout.LayoutParams(1, 1));
        requestAllFilesAccessOnce();
    }

    /**
     * One-time opt-in prompt for "All files access" so Aseprite's built-in
     * file dialog can save/open anywhere on shared storage. Without it,
     * scoped storage only allows the app-specific files directory
     * (Android/data/org.aseprite.android/files). Denying is fine: the app
     * keeps working, just confined to its own folder. The user can also
     * grant it later in Settings > Apps > Aseprite > All files access.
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
                    getSharedPreferences("aseprite-android", Context.MODE_PRIVATE);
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
        // Never suppress repeated show requests: the user may have dismissed
        // the IME with the system back/hide button without Aseprite knowing.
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
