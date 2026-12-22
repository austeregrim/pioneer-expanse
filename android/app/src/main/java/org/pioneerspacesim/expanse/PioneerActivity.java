package org.pioneerspacesim.expanse;

import android.os.Build;
import android.os.Bundle;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.window.OnBackInvokedDispatcher;

import org.libsdl.app.SDLActivity;

import java.io.File;

public class PioneerActivity extends SDLActivity {
    private static final String TAG = "Pioneer";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Must set environment variables BEFORE super.onCreate() loads libmain.so,
        // because FileSystem.cpp initializes static FileSourceFS objects using
        // GetDataDir() and GetUserDir().
        File base = getExternalFilesDir(null);
        if (base == null) {
            base = getFilesDir();
        }
        File userDir = new File(base, "user");
        File dataDir = new File(base, "data");
        //noinspection ResultOfMethodCallIgnored
        userDir.mkdirs();
        //noinspection ResultOfMethodCallIgnored
        dataDir.mkdirs();

        try {
            Os.setenv("PIONEER_USER_DIR", userDir.getAbsolutePath(), true);
            Os.setenv("PIONEER_DATA_DIR", dataDir.getAbsolutePath(), true);
            Os.setenv("PIONEER_LOCAL_DATA_ONLY", "1", true);
            Os.setenv("PIONEER_SAFE_INSETS", "0,0,0,0", true);
            Log.i(TAG, "PIONEER_USER_DIR=" + userDir.getAbsolutePath());
            Log.i(TAG, "PIONEER_DATA_DIR=" + dataDir.getAbsolutePath());
        } catch (ErrnoException e) {
            Log.e(TAG, "Failed to set Pioneer storage env vars", e);
        }

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }

        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                () -> {
                    SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_BACK);
                    SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_BACK);
                }
            );
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            getWindow().getDecorView().setOnApplyWindowInsetsListener((v, insets) -> {
                updateSafeInsets(insets);
                return v.onApplyWindowInsets(insets);
            });
        }
        applyImmersiveMode();
    }

    private void updateSafeInsets(WindowInsets insets) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P && insets != null) {
            DisplayCutout cutout = insets.getDisplayCutout();
            int l = cutout != null ? cutout.getSafeInsetLeft() : 0;
            int t = cutout != null ? cutout.getSafeInsetTop() : 0;
            int r = cutout != null ? cutout.getSafeInsetRight() : 0;
            int b = cutout != null ? cutout.getSafeInsetBottom() : 0;
            try {
                Os.setenv("PIONEER_SAFE_INSETS", l + "," + t + "," + r + "," + b, true);
            } catch (ErrnoException ignored) {
            }
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyImmersiveMode();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveMode();
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                updateSafeInsets(getWindow().getDecorView().getRootWindowInsets());
            }
        }
    }

    private void applyImmersiveMode() {
        View decor = getWindow().getDecorView();
        decor.setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_FULLSCREEN
        );
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL2",
            "main"
        };
    }

    @Override
    protected String[] getArguments() {
        return new String[0];
    }
}
