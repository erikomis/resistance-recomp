package io.github.resistancerecomp;

import android.content.Intent;
import android.os.Bundle;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.security.SecureRandom;
import android.view.ViewGroup;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

/**
 * SDL's activity with the front end: libmain.so is the recompiled EBOOT
 * (project/, RES_ANDROID_LIB=main). The campaign is game.self, another
 * recompiled executable: ResGameActivity runs it (libgame.so) in its own
 * process. sys_game_process_exitspawn calls spawnPeer from native code
 * (project/res_android.cpp) to start the other one, then ends this process.
 */
public class ResActivity extends SDLActivity {
    static final String EXTRA_ENV = "res_env";
    static final String EXTRA_TOKEN = "res_token";

    /** One-use handoff token, in this app's private storage: only a spawn
     *  started by this app (spawnPeer) knows it. This activity is exported
     *  (it is the launcher), so another app could send res_env; without the
     *  matching token the environment is ignored. */
    private File tokenFile() { return new File(getFilesDir(), "tmp/spawn_token"); }

    private boolean takeToken(String token) {
        File f = tokenFile();
        try {
            if (token == null || !f.isFile()) return false;
            byte[] want = Files.readAllBytes(f.toPath());
            return MessageDigest.isEqual(want, token.getBytes(StandardCharsets.US_ASCII));
        } catch (Exception e) {
            return false;
        } finally {
            f.delete();
        }
    }

    /** The recompiled executable this activity runs. */
    protected String gameLibrary() { return "main"; }

    @Override
    protected String[] getLibraries() {
        // The NDK's shared C++ runtime first: libSDL2.so and the game need it.
        return new String[] { "c++_shared", "SDL2", gameLibrary() };
    }

    /** The spawn's environment, as "--env NAME=value" pairs (res_android.cpp).
     *  Also forwards RecompLauncher Android launch extras (RECOMPLAUNCHER,
     *  RL_SESSION) without requiring the internal exitspawn token. */
    @Override
    protected String[] getArguments() {
        Intent i = getIntent();
        if (i == null) return new String[0];
        java.util.ArrayList<String> out = new java.util.ArrayList<>();
        String rlFlag = i.getStringExtra("RECOMPLAUNCHER");
        if ("1".equals(rlFlag)) {
            out.add("--env");
            out.add("RECOMPLAUNCHER=1");
        }
        String rlSession = i.getStringExtra("RL_SESSION");
        if (rlSession != null && rlSession.startsWith("tcp:") && rlSession.length() <= 256) {
            out.add("--env");
            out.add("RL_SESSION=" + rlSession);
        }
        String[] env = i.getStringArrayExtra(EXTRA_ENV);
        if (env != null) {
            if (!takeToken(i.getStringExtra(EXTRA_TOKEN))) {
                android.util.Log.w("Resistance", "spawn environment without a valid token ignored");
            } else {
                for (int k = 0; k < env.length; k++) {
                    out.add("--env");
                    out.add(env[k]);
                }
            }
        }
        return out.toArray(new String[0]);
    }

    /** Called from native code on a guest thread: start the other executable. */
    public void spawnPeer(String target, String[] env) {
        Class<?> cls = "game".equals(target) ? ResGameActivity.class : ResActivity.class;
        Intent i = new Intent(this, cls);
        byte[] raw = new byte[32];
        new SecureRandom().nextBytes(raw);
        StringBuilder token = new StringBuilder();
        for (byte b : raw) token.append(String.format("%02x", b & 0xff));
        File f = tokenFile();
        f.getParentFile().mkdirs();
        try (FileOutputStream o = new FileOutputStream(f)) {
            o.write(token.toString().getBytes(StandardCharsets.US_ASCII));
        } catch (Exception e) {
            android.util.Log.e("Resistance", "spawn token not written: " + e);
            return;
        }
        i.putExtra(EXTRA_ENV, env);
        i.putExtra(EXTRA_TOKEN, token.toString());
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
