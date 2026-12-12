package io.github.resistancerecomp;

import android.content.Intent;
import android.os.Bundle;
import android.view.ViewGroup;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

/**
 * SDL's activity with the front end: libmain.so is the recompiled EBOOT
 * (port/, RES_ANDROID_LIB=main). The campaign is game.self, another
 * recompiled executable: ResGameActivity runs it (libgame.so) in its own
 * process. sys_game_process_exitspawn calls spawnPeer from native code
 * (port/res_android.cpp) to start the other one, then ends this process.
 */
public class ResActivity extends SDLActivity {
    static final String EXTRA_ENV = "res_env";

    /** The recompiled executable this activity runs. */
    protected String gameLibrary() { return "main"; }

    @Override
    protected String[] getLibraries() {
        // The NDK's shared C++ runtime first: libSDL2.so and the game need it.
        return new String[] { "c++_shared", "SDL2", gameLibrary() };
    }

    /** The spawn's environment, as "--env NAME=value" pairs (res_android.cpp). */
    @Override
    protected String[] getArguments() {
        Intent i = getIntent();
        String[] env = i != null ? i.getStringArrayExtra(EXTRA_ENV) : null;
        if (env == null) return new String[0];
        String[] args = new String[env.length * 2];
        for (int k = 0; k < env.length; k++) {
            args[2 * k] = "--env";
            args[2 * k + 1] = env[k];
        }
        return args;
    }

    /** Called from native code on a guest thread: start the other executable. */
    public void spawnPeer(String target, String[] env) {
        Class<?> cls = "game".equals(target) ? ResGameActivity.class : ResActivity.class;
        Intent i = new Intent(this, cls);
        i.putExtra(EXTRA_ENV, env);
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
        startActivity(i);
        overridePendingTransition(0, 0);
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        // The on-screen controls (TouchPad.java), over the game's surface.
        if (!mBrokenLibraries && mLayout != null)
            mLayout.addView(new TouchPad(this), new ViewGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }
}
