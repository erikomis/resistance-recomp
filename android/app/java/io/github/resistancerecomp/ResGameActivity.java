package io.github.resistancerecomp;

/**
 * The campaign: libgame.so is the recompiled v1.7 game.self
 * (port/, RES_ANDROID_LIB=game). It runs in its own process (":game" in
 * the manifest), so the two recompiled executables never share one, as on
 * the console, where exitspawn replaces the whole process.
 */
public class ResGameActivity extends ResActivity {
    @Override
    protected String gameLibrary() { return "game"; }
}
