package io.github.resistancerecomp;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.Looper;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

/**
 * Mobile-FPS on-screen controls for Resistance: Fall of Man (CoD Mobile /
 * PUBG Mobile ergonomics), drawn over the game and forwarded to
 * port/res_touch.cpp as an SDL virtual game controller.
 *
 * Key responsiveness features:
 * - Left half: floating movement stick across the entire free left zone with
 *   smart base follow (instant strafe reversal) and Resistance deadzone
 *   compensation (~23% floor so micro-movements register immediately).
 * - Right half: direct camera look across the entire free right zone. The
 *   finger's travel turns the view itself in the game's own look code
 *   (res_touch.cpp -> mouselook.cpp hooks), like CoD Mobile / PUBG Mobile:
 *   no stick ramp, no speed cap, no drift. The right stick is still fed from
 *   the same drags for vehicles and turrets.
 * - Unbuffered touch dispatch: moves arrive as the panel reports them, not
 *   batched to the next display frame.
 * - Aim-while-firing / aim-while-ADS: dragging the thumb while holding the
 *   right Fire (R1), Aim/Scope (R3) or Alt Fire (L1) button seamlessly steers
 *   the camera, just like Call of Duty: Mobile and PUBG Mobile.
 * - Secondary left-side Fire button (R1) above the movement stick for 2-thumb
 *   hipfire or 3-finger claw (toggleable in the layout editor).
 * - Button & trigger tap latch in native code so fast taps never drop at 30 fps.
 * - Tap the top-center eye to hide/show controls; hold it (500 ms) to open the
 *   layout editor (drag any control, size, opacity, aim speed, left-fire, Y invert).
 * - Physical gamepads automatically hide the overlay and take over.
 */
public class TouchPad extends View implements InputManager.InputDeviceListener {
    static native int nativeAttach();
    static native void nativeDetach();
    static native void nativeState(int buttons, int lx, int ly, int rx, int ry, int l2, int r2);
    static native void nativeLookDelta(float dxUnits, float dyUnits);
    static native void nativeLookCancel();
    static native void nativeLookRaw(float dxUnits, float dyUnits);

    // SDL_GameControllerButton bits.
    static final int A = 0, B = 1, X = 2, Y = 3, BACK = 4, START = 6,
            L3 = 7, R3 = 8, L1 = 9, R1 = 10, UP = 11, DOWN = 12, LEFT = 13, RIGHT = 14;
    // Pseudo buttons for the analog triggers.
    static final int L2 = 30, R2 = 31;

    static final int STYLE_NORMAL = 0, STYLE_FIRE = 1, STYLE_AIM = 2;

    static final class Btn {
        final int bit;
        final String key, glyph, label;
        final int color, style;
        final boolean aimDrag;          // dragging while holding also steers camera
        boolean visible = true;
        float cx, cy, r, hw, hh;        // current drawn geometry
        float r0, hw0, hh0, s = 1f;     // default size and editor scale
        boolean pill;
        int pointer = -1;               // active touch pointer id, -1 if released
        float dragX, dragY;             // last position for aim-while-firing
        boolean dragActive;

        Btn(int bit, String key, String glyph, String label, int color, int style, boolean aimDrag) {
            this.bit = bit; this.key = key; this.glyph = glyph; this.label = label;
            this.color = color; this.style = style; this.aimDrag = aimDrag;
        }
        void size() { r = r0 * s; hw = hw0 * s; hh = hh0 * s; }
        boolean hit(float x, float y, float slop) {
            if (!visible) return false;
            if (pill) return Math.abs(x - cx) <= hw * slop && Math.abs(y - cy) <= hh * slop;
            float dx = x - cx, dy = y - cy;
            return dx * dx + dy * dy <= (r * slop) * (r * slop);
        }
        void release() { pointer = -1; dragActive = false; }
    }

    /** Floating FPS movement stick with smart base follow and deadzone compensation. */
    static final class Stick {
        final RectF zone = new RectF();
        float homeX, homeY, cx, cy, kx, ky, radius, radius0, s = 1f;
        float minX, maxX, minY, maxY;
        int pointer = -1;
        int ax, ay;                     // -32768..32767
        float normX, normY, mag;        // visual feedback

        void reset() {
            pointer = -1; ax = ay = 0; normX = normY = mag = 0f;
            cx = kx = homeX; cy = ky = homeY;
        }

        void move(float x, float y) {
            float dx = x - cx, dy = y - cy;
            float d = (float) Math.sqrt(dx * dx + dy * dy);
            // Pull base smoothly along when thumb exceeds rim, clamped inside
            // comfortable bounds, so strafe reversals respond immediately.
            if (d > radius) {
                float pull = (d - radius) / d;
                cx = clamp(cx + dx * pull, minX, maxX);
                cy = clamp(cy + dy * pull, minY, maxY);
                dx = x - cx; dy = y - cy;
                d = (float) Math.sqrt(dx * dx + dy * dy);
                if (d > radius) {
                    float c = radius / d;
                    dx *= c; dy *= c; d = radius;
                }
            }
            kx = cx + dx; ky = cy + dy;
            float m = radius > 0f ? Math.min(1f, d / radius) : 0f;
            mag = m;
            final float fingerDead = 0.06f;  // tight finger deadzone
            final float fullAt     = 0.56f;  // full run speed without thumb strain
            final float gameDead   = 0.23f;  // jump past Resistance's ~23% stick deadzone
            if (m < fingerDead || d < 1e-4f) {
                ax = ay = 0; normX = normY = 0f;
                return;
            }
            float dirX = dx / d, dirY = dy / d;
            normX = dirX; normY = dirY;
            float t = Math.min(1f, (m - fingerDead) / (fullAt - fingerDead));
            float out = gameDead + (1f - gameDead) * t;
            ax = Math.round(dirX * out * 32767f);
            ay = Math.round(dirY * out * 32767f);
        }
    }

    // Buttons (ordered by hit priority: Fire/Aim first, then face & shoulders).
    private final Btn btnFireR = new Btn(R1, "b10",  "",       "Atirar",     Color.rgb(255, 138, 60),  STYLE_FIRE,   true);
    private final Btn btnFireL = new Btn(R1, "b10L", "",       "Atirar",     Color.rgb(255, 138, 60),  STYLE_FIRE,   false);
    private final Btn btnAim   = new Btn(R3, "b8",   "",       "Mira",       Color.rgb(110, 215, 255), STYLE_AIM,    true);
    private final Btn btnAlt   = new Btn(L1, "b9",   "ALT",    "Alt",        Color.rgb(255, 210, 120), STYLE_NORMAL, true);
    private final Btn btnA     = new Btn(A,  "b0",   "✕",      "Pular",      Color.rgb(130, 175, 255), STYLE_NORMAL, false);
    private final Btn btnB     = new Btn(B,  "b1",   "○",      "Agachar",    Color.rgb(255, 120, 120), STYLE_NORMAL, false);
    private final Btn btnX     = new Btn(X,  "b2",   "□",      "Recarregar", Color.rgb(240, 140, 225), STYLE_NORMAL, false);
    private final Btn btnY     = new Btn(Y,  "b3",   "△",      "Arma",       Color.rgb(100, 230, 180), STYLE_NORMAL, false);
    private final Btn btnR2    = new Btn(R2, "b31",  "R2",     "Armas",      Color.rgb(255, 215, 100), STYLE_NORMAL, false);
    private final Btn btnL2    = new Btn(L2, "b30",  "L2",     "Agachar",    Color.rgb(210, 220, 235), STYLE_NORMAL, false);
    private final Btn btnBack  = new Btn(BACK,  "b4", "SELECT", "",          Color.WHITE,              STYLE_NORMAL, false);
    private final Btn btnStart = new Btn(START, "b6", "START",  "",          Color.WHITE,              STYLE_NORMAL, false);

    private final Btn[] btns = {
        btnFireR, btnFireL, btnAim, btnAlt,
        btnA, btnB, btnX, btnY,
        btnR2, btnL2, btnBack, btnStart
    };
    private final Btn eye = new Btn(-1, "eye", "◉", "", Color.WHITE, STYLE_NORMAL, false);
    private final Stick left = new Stick();

    // Right-half camera look zone (finger deltas -> nativeLookDelta).
    private final RectF lookZone = new RectF();
    private int lookPointer = -1;
    private float lookX, lookY, lookFull, aimDragSlop, lookSens;
    private boolean invertY, showLeftFire;

    // Compact 8-way tactile cross D-pad.
    private float padX, padY, padR, padArm, padS = 1f, padArm0, padR0;
    private int padPointer = -1, padBits;
    private static final int PAD_MASK = (1 << UP) | (1 << DOWN) | (1 << LEFT) | (1 << RIGHT);

    private int pressed;                         // live bitmask (L2/R2 included)
    private boolean hidden, physical, attached;
    private int sentButtons = -1, sentLx, sentLy, sentL2, sentR2;
    private float u = 1f;
    private int viewW, viewH;
    private static final int LAYOUT_VER = 2;
    private static final int OPACITY_DEF = 0x78;
    private int opacity;

    // ---- layout editor ------------------------------------------------------
    private static final long EDIT_PRESS_MS = 500;
    private boolean editing;
    private int eyePointer = -1;
    private boolean eyeLong;
    private final Runnable eyeHeld = new Runnable() {
        @Override public void run() {
            if (eyePointer < 0) return;
            eyeLong = true;
            enterEdit();
        }
    };
    private static final Object PAD_EL = new Object(), MOVE_EL = new Object();
    private Object sel;                          // Btn, PAD_EL, MOVE_EL or null (= all)
    private int dragPointer = -1;
    private float dragX, dragY;
    private boolean dragMoved;
    private static final int E_SIZE_DN = 0, E_SIZE_UP = 1, E_OPA_DN = 2, E_OPA_UP = 3,
            E_AIM_DN = 4, E_AIM_UP = 5, E_LFIRE = 6, E_INVY = 7, E_RESET = 8, E_DONE = 9;
    private final Btn[] edBtns = new Btn[10];

    private final RectF pillRect = new RectF();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final SharedPreferences prefs;

    public TouchPad(Context c) {
        super(c);
        prefs = c.getSharedPreferences("touchpad", Context.MODE_PRIVATE);
        migratePrefsIfNeeded();
        hidden = prefs.getBoolean("hidden", false);
        opacity = prefs.getInt("opacity", OPACITY_DEF);
        lookSens = prefs.getFloat("lookSens", 1.0f);
        invertY = prefs.getBoolean("invertY", false);
        showLeftFire = prefs.getBoolean("showLeftFire", true);
        btnFireL.visible = showLeftFire;

        for (int i = 0; i < edBtns.length; i++) {
            edBtns[i] = new Btn(-1, "ed" + i, "", "", Color.WHITE, STYLE_NORMAL, false);
            edBtns[i].pill = true;
        }
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeCap(Paint.Cap.ROUND);
        text.setTextAlign(Paint.Align.CENTER);
        InputManager im = (InputManager) c.getSystemService(Context.INPUT_SERVICE);
        if (im != null) im.registerInputDeviceListener(this, ui);
        physical = hasPhysicalController();
        ui.post(attachLoop);
    }

    /** Upgrade pre-FPS layouts once to the new ergonomic defaults while keeping
     *  the player's opacity and aim sensitivity preferences. */
    private void migratePrefsIfNeeded() {
        int ver = prefs.getInt("layoutVer", 1);
        if (ver >= LAYOUT_VER) return;
        SharedPreferences.Editor ed = prefs.edit();
        for (String k : prefs.getAll().keySet()) {
            if (k.startsWith("L_")) ed.remove(k);
        }
        ed.putInt("layoutVer", LAYOUT_VER).apply();
    }

    // ---- attach / physical controllers ------------------------------------

    private final Runnable attachLoop = new Runnable() {
        @Override public void run() {
            if (physical) { if (attached) { nativeDetach(); attached = false; } return; }
            if (!attached) attached = nativeAttach() != 0;
            if (!attached) ui.postDelayed(this, 400);
            else { sentButtons = -1; send(); }
        }
    };

    private static boolean hasPhysicalController() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d == null || d.isVirtual()) continue;
            int s = d.getSources();
            if ((s & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                    || (s & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return true;
        }
        return false;
    }

    private void devicesChanged() {
        boolean p = hasPhysicalController();
        if (p == physical) return;
        physical = p;
        editing = false;
        releaseAll();
        ui.removeCallbacks(attachLoop);
        ui.post(attachLoop);
        invalidate();
    }

    @Override public void onInputDeviceAdded(int id) { devicesChanged(); }
    @Override public void onInputDeviceRemoved(int id) { devicesChanged(); }
    @Override public void onInputDeviceChanged(int id) { devicesChanged(); }

    // ---- layout ------------------------------------------------------------

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        viewW = w; viewH = h;
        u = Math.min(w, h) / 100f;
        defaultLayout(w, h);
        loadLayout(w, h);
        applySizes();

        // Editor panel: two columns centred on screen.
        float colX = 13.0f * u, rowY = 7.4f * u, top = h / 2f - 14.5f * u;
        for (int i = 0; i < edBtns.length; i++) {
            Btn b = edBtns[i];
            b.cx = w / 2f + (i % 2 == 0 ? -colX : colX);
            b.cy = top + (i / 2) * rowY;
            b.hw0 = 12.0f * u; b.hh0 = 3.0f * u;
            b.size();
        }

        text.setTextSize(4.0f * u);
        stroke.setStrokeWidth(0.45f * u);
        invalidate();
    }

    /** CoD Mobile / PUBG Mobile inspired FPS layout with generous spacing and
     *  clear right-half look surface. */
    private void defaultLayout(int w, int h) {
        // Right side: big Fire button at thumb rest, ergonomic arc around it.
        place(btnFireR, w - 24.0f * u, h - 22.0f * u, 8.6f * u);
        place(btnA,     w -  8.5f * u, h - 12.0f * u, 5.8f * u);   // Jump
        place(btnB,     w -  8.5f * u, h - 26.5f * u, 5.5f * u);   // Crouch
        place(btnAim,   w -  9.5f * u, h - 41.5f * u, 6.2f * u);   // ADS / Scope
        place(btnX,     w - 23.0f * u, h - 40.0f * u, 5.7f * u);   // Reload
        place(btnAlt,   w - 39.5f * u, h - 15.0f * u, 5.8f * u);   // Alt Fire
        place(btnY,     w - 38.5f * u, h - 31.0f * u, 5.5f * u);   // Switch Weapon
        place(btnR2,    w - 37.0f * u, h - 46.0f * u, 5.3f * u);   // Weapon Wheel

        // Left side: secondary Fire button above floating movement stick, compact
        // cross D-Pad and L2 in the top-left corner.
        place(btnFireL, 11.0f * u, 42.5f * u, 7.0f * u);
        place(btnL2,    28.0f * u, 15.0f * u, 5.1f * u);
        padX = 13.0f * u; padY = 19.5f * u; padArm0 = 5.4f * u; padR0 = 9.4f * u; padS = 1f;

        // Top centre: unobtrusive menu controls.
        place(btnBack,  w / 2f - 14.0f * u, 6.0f * u, 4.2f * u);
        place(btnStart, w / 2f + 14.0f * u, 6.0f * u, 4.2f * u);
        eye.cx = w / 2f; eye.cy = 6.0f * u; eye.r0 = 4.2f * u; eye.size();

        // Floating movement stick home (entire free left half activates it).
        left.radius0 = 12.5f * u;
        left.s = 1f;
        left.homeX = 22.0f * u;
        left.homeY = h - 24.0f * u;
        for (Btn b : btns) b.s = 1f;
    }

    private static void place(Btn b, float x, float y, float r) {
        b.cx = x; b.cy = y; b.r0 = r;
    }

    private void applySizes() {
        btnFireL.visible = showLeftFire;
        for (Btn b : btns) b.size();
        padArm = padArm0 * padS;
        padR = padR0 * padS;

        left.radius = left.radius0 * left.s;
        left.zone.set(0, 12.0f * u, viewW * 0.46f, viewH);
        left.minX = left.radius * 0.65f;
        left.maxX = Math.max(left.minX + 1f, viewW * 0.46f - left.radius * 0.4f);
        left.minY = 14.0f * u + left.radius * 0.4f;
        left.maxY = Math.max(left.minY + 1f, viewH - left.radius * 0.65f);
        left.reset();

        lookZone.set(viewW * 0.46f, 12.0f * u, viewW, viewH);
        // Normalized units for full turn speed (1.0 per 16.67 ms): tuned for
        // crisp FPS flicks while staying controllable for small headshots.
        lookFull = 1.95f * u / lookSens;
        aimDragSlop = 0.30f * u;
        lookRelease();
    }

    private static String keyOf(Object el) {
        if (el == PAD_EL) return "pad";
        if (el == MOVE_EL) return "move";
        return ((Btn) el).key;
    }

    private void loadLayout(int w, int h) {
        for (Btn b : btns) {
            float[] v = loadEl(b.key);
            if (v != null) { b.cx = v[0] * w; b.cy = v[1] * h; b.s = v[2]; }
        }
        float[] v = loadEl("pad");
        if (v != null) { padX = v[0] * w; padY = v[1] * h; padS = v[2]; }
        v = loadEl("move");
        if (v != null) { left.homeX = v[0] * w; left.homeY = v[1] * h; left.s = v[2]; }
    }

    private float[] loadEl(String key) {
        String s = prefs.getString("L_" + key, null);
        if (s == null) return null;
        String[] p = s.split(",");
        if (p.length != 3) return null;
        try {
            return new float[] { Float.parseFloat(p[0]), Float.parseFloat(p[1]), Float.parseFloat(p[2]) };
        } catch (NumberFormatException e) {
            return null;
        }
    }

    private void saveEl(Object el) {
        float x, y, s;
        if (el == PAD_EL) { x = padX; y = padY; s = padS; }
        else if (el == MOVE_EL) { x = left.homeX; y = left.homeY; s = left.s; }
        else { Btn b = (Btn) el; x = b.cx; y = b.cy; s = b.s; }
        prefs.edit().putString("L_" + keyOf(el),
                (x / viewW) + "," + (y / viewH) + "," + s).apply();
    }

    // ---- drawing -----------------------------------------------------------

    @Override
    protected void onDraw(Canvas c) {
        if (physical) return;
        if (editing) { drawEditor(c); return; }
        drawButton(c, eye, hidden ? 0x50 : 0x90, false);
        if (hidden) return;
        drawStick(c, left, opacity);
        if (lookPointer >= 0) {
            fill.setColor(Color.argb(0x28, 255, 255, 255));
            c.drawCircle(lookX, lookY, 3.2f * u, fill);
            stroke.setColor(Color.argb(0x55, 255, 255, 255));
            c.drawCircle(lookX, lookY, 3.2f * u, stroke);
        }
        drawPad(c, opacity);
        for (Btn b : btns) {
            if (b.visible) drawButton(c, b, opacity, b.pointer >= 0);
        }
    }

    private static int a8(float v) { return Math.max(0, Math.min(0xFF, Math.round(v))); }

    /** Tactical cross D-pad inside a clean circular rim. */
    private void drawPad(Canvas c, int alpha) {
        float k = alpha / (float) OPACITY_DEF;
        fill.setColor(Color.argb(a8(0x36 * k), 0, 0, 0));
        c.drawCircle(padX, padY, padR, fill);
        stroke.setColor(Color.argb(a8(0x68 * k), 255, 255, 255));
        c.drawCircle(padX, padY, padR, stroke);

        float armW = padArm * 0.52f;
        float armLen = padR * 0.86f;
        float cr = armW * 0.35f;

        // Cross base.
        fill.setColor(Color.argb(a8(0x30 * k), 255, 255, 255));
        pillRect.set(padX - armW, padY - armLen, padX + armW, padY + armLen);
        c.drawRoundRect(pillRect, cr, cr, fill);
        pillRect.set(padX - armLen, padY - armW, padX + armLen, padY + armW);
        c.drawRoundRect(pillRect, cr, cr, fill);

        // Highlight active direction arms.
        int hi = Color.argb(0xC8, 255, 255, 255);
        if ((padBits & (1 << UP)) != 0) {
            fill.setColor(hi);
            pillRect.set(padX - armW, padY - armLen, padX + armW, padY - armW * 0.5f);
            c.drawRoundRect(pillRect, cr, cr, fill);
        }
        if ((padBits & (1 << DOWN)) != 0) {
            fill.setColor(hi);
            pillRect.set(padX - armW, padY + armW * 0.5f, padX + armW, padY + armLen);
            c.drawRoundRect(pillRect, cr, cr, fill);
        }
        if ((padBits & (1 << LEFT)) != 0) {
            fill.setColor(hi);
            pillRect.set(padX - armLen, padY - armW, padX - armW * 0.5f, padY + armW);
            c.drawRoundRect(pillRect, cr, cr, fill);
        }
        if ((padBits & (1 << RIGHT)) != 0) {
            fill.setColor(hi);
            pillRect.set(padX + armW * 0.5f, padY - armW, padX + armLen, padY + armW);
            c.drawRoundRect(pillRect, cr, cr, fill);
        }

        // Subtle direction arrows.
        float oldSize = text.getTextSize();
        text.setTextSize(padArm * 0.52f);
        text.setColor(Color.argb(a8(0xB0 * k), 255, 255, 255));
        float off = padArm * 1.05f;
        float ty = text.getTextSize() * 0.35f;
        c.drawText("▲", padX, padY - off + ty, text);
        c.drawText("▼", padX, padY + off + ty, text);
        c.drawText("◀", padX - off, padY + ty, text);
        c.drawText("▶", padX + off, padY + ty, text);
        text.setTextSize(oldSize);
    }

    private void drawButton(Canvas c, Btn b, int alpha, boolean down) {
        int cr = Color.red(b.color), cg = Color.green(b.color), cb = Color.blue(b.color);
        if (b.style == STYLE_FIRE) {
            fill.setColor(down ? Color.argb(0xCC, cr, cg, cb) : Color.argb(a8(alpha * 0.45f), cr / 3, cg / 3, cb / 3));
        } else if (b.style == STYLE_AIM) {
            fill.setColor(down ? Color.argb(0xB8, cr, cg, cb) : Color.argb(a8(alpha * 0.42f), 0, 20, 32));
        } else {
            fill.setColor(down ? Color.argb(0xB0, 255, 255, 255) : Color.argb(alpha / 2, 0, 0, 0));
        }
        c.drawCircle(b.cx, b.cy, b.r, fill);

        float oldStroke = stroke.getStrokeWidth();
        stroke.setStrokeWidth(b.style == STYLE_FIRE ? oldStroke * 1.45f : oldStroke);
        stroke.setColor(Color.argb(a8(down ? 0xF0 : alpha + 0x48), cr, cg, cb));
        c.drawCircle(b.cx, b.cy, b.r, stroke);
        stroke.setStrokeWidth(oldStroke);

        // Tactical vector icons for Fire & Aim buttons, glyphs for others.
        if (b.style == STYLE_FIRE) {
            drawFireIcon(c, b.cx, b.cy, b.r * 0.48f, down ? Color.BLACK : Color.argb(a8(alpha + 0x70), cr, cg, cb));
        } else if (b.style == STYLE_AIM) {
            drawAimIcon(c, b.cx, b.cy, b.r * 0.50f, down ? Color.BLACK : Color.argb(a8(alpha + 0x70), cr, cg, cb));
        } else {
            float size = text.getTextSize();
            boolean small = b.glyph.length() > 2;
            text.setTextSize(small ? size * 0.56f * b.s : b.r * 0.90f);
            text.setColor(down ? Color.BLACK : Color.argb(a8(alpha + 0x65), cr, cg, cb));
            c.drawText(b.glyph, b.cx, b.cy + text.getTextSize() * 0.35f, text);
            text.setTextSize(size);
        }

        if (!b.label.isEmpty()) {
            float size = text.getTextSize();
            float k = Math.max(0.78f, Math.min(1.25f, b.s));
            text.setTextSize(size * 0.52f * k);
            text.setColor(Color.argb(a8(alpha + 0x55), 255, 255, 255));
            c.drawText(b.label, b.cx, b.cy + b.r + size * 0.58f * k, text);
            text.setTextSize(size);
        }
    }

    /** Reticle / bullet-burst icon for primary & secondary Fire buttons. */
    private void drawFireIcon(Canvas c, float cx, float cy, float r, int color) {
        float oldW = stroke.getStrokeWidth();
        stroke.setStrokeWidth(Math.max(2f, r * 0.16f));
        stroke.setColor(color);
        c.drawCircle(cx, cy, r * 0.62f, stroke);
        float in = r * 0.34f, out = r * 1.05f;
        c.drawLine(cx - out, cy, cx - in, cy, stroke);
        c.drawLine(cx + in, cy, cx + out, cy, stroke);
        c.drawLine(cx, cy - out, cx, cy - in, stroke);
        c.drawLine(cx, cy + in, cx, cy + out, stroke);
        fill.setColor(color);
        c.drawCircle(cx, cy, r * 0.18f, fill);
        stroke.setStrokeWidth(oldW);
    }

    /** Scope / ADS crosshair icon for the Aim (R3) button. */
    private void drawAimIcon(Canvas c, float cx, float cy, float r, int color) {
        float oldW = stroke.getStrokeWidth();
        stroke.setStrokeWidth(Math.max(2f, r * 0.15f));
        stroke.setColor(color);
        c.drawCircle(cx, cy, r * 0.85f, stroke);
        float gap = r * 0.28f, len = r * 0.95f;
        c.drawLine(cx - len, cy, cx - gap, cy, stroke);
        c.drawLine(cx + gap, cy, cx + len, cy, stroke);
        c.drawLine(cx, cy - len, cx, cy - gap, stroke);
        c.drawLine(cx, cy + gap, cx, cy + len, stroke);
        stroke.setStrokeWidth(oldW);
    }

    private void drawStick(Canvas c, Stick s, int alpha) {
        float k = alpha / (float) OPACITY_DEF;
        boolean active = s.pointer >= 0;
        fill.setColor(Color.argb(a8((active ? 0x48 : 0x32) * k), 0, 0, 0));
        c.drawCircle(s.cx, s.cy, s.radius, fill);
        stroke.setColor(Color.argb(a8((active ? 0xB8 : 0x80) * k), 255, 255, 255));
        c.drawCircle(s.cx, s.cy, s.radius, stroke);

        // Subtle inner guide ring + N/S/E/W directional pips.
        float oldW = stroke.getStrokeWidth();
        stroke.setStrokeWidth(oldW * 0.65f);
        stroke.setColor(Color.argb(a8(0x38 * k), 255, 255, 255));
        c.drawCircle(s.cx, s.cy, s.radius * 0.56f, stroke);
        stroke.setStrokeWidth(oldW);

        fill.setColor(Color.argb(a8(0x55 * k), 255, 255, 255));
        float pip = s.radius * 0.82f, pr = Math.max(2f, s.radius * 0.045f);
        c.drawCircle(s.cx, s.cy - pip, pr, fill);
        c.drawCircle(s.cx, s.cy + pip, pr, fill);
        c.drawCircle(s.cx - pip, s.cy, pr, fill);
        c.drawCircle(s.cx + pip, s.cy, pr, fill);

        // Active directional highlight arc on the outer rim.
        if (active && s.mag >= 0.06f) {
            float deg = (float) Math.toDegrees(Math.atan2(s.normY, s.normX));
            stroke.setStrokeWidth(oldW * 2.0f);
            stroke.setColor(Color.argb(0xD8, 120, 210, 255));
            pillRect.set(s.cx - s.radius, s.cy - s.radius, s.cx + s.radius, s.cy + s.radius);
            c.drawArc(pillRect, deg - 32f, 64f, false, stroke);
            stroke.setStrokeWidth(oldW);
        }

        // Thumb knob.
        fill.setColor(Color.argb(active ? 0xD8 : a8(0x78 * k), 255, 255, 255));
        c.drawCircle(s.kx, s.ky, s.radius * 0.40f, fill);
    }

    private void drawEditor(Canvas c) {
        c.drawColor(Color.argb(0x78, 0, 0, 0));
        drawButton(c, eye, 0xA0, false);
        drawStick(c, left, opacity);
        drawPad(c, opacity);
        for (Btn b : btns) {
            if (b.visible) drawButton(c, b, opacity, false);
        }
        stroke.setColor(sel == null ? Color.argb(0x70, 255, 220, 60) : Color.argb(0xE8, 255, 220, 60));
        for (Object el : elements())
            if (sel == null || sel == el) haloOf(c, el);

        float size = text.getTextSize();
        float w2 = viewW / 2f;
        text.setColor(Color.WHITE);
        text.setTextSize(2.6f * u);
        float top = edBtns[0].cy - edBtns[0].hh - 5.2f * u;
        c.drawText("Editar controles: arraste para mover", w2, top, text);
        text.setTextSize(2.0f * u);
        c.drawText(sel == null ? "Nada escolhido: Tamanho muda todos. Toque num controle para escolher."
                               : "Tamanho muda só o escolhido. Toque fora para escolher todos.",
                w2, top + 3.2f * u, text);
        for (int i = 0; i < edBtns.length; i++) {
            Btn b = edBtns[i];
            fill.setColor(Color.argb(0xCC, 20, 22, 28));
            stroke.setColor(Color.argb(0xD8, i == E_DONE ? 120 : 255, 255, i == E_DONE ? 120 : 255));
            pillRect.set(b.cx - b.hw, b.cy - b.hh, b.cx + b.hw, b.cy + b.hh);
            c.drawRoundRect(pillRect, b.hh, b.hh, fill);
            c.drawRoundRect(pillRect, b.hh, b.hh, stroke);
            text.setColor(Color.WHITE);
            text.setTextSize(b.hh * 0.74f);
            c.drawText(edLabel(i), b.cx, b.cy + text.getTextSize() * 0.35f, text);
        }
        text.setTextSize(size);
    }

    private String edLabel(int i) {
        switch (i) {
            case E_SIZE_DN: return "Tamanho −";
            case E_SIZE_UP: return "Tamanho +";
            case E_OPA_DN:  return "Opacidade −";
            case E_OPA_UP:  return "Opacidade + (" + Math.round(opacity * 100f / 0xC0) + "%)";
            case E_AIM_DN:  return "Sensib. −";
            case E_AIM_UP:  return "Sensib. + (" + String.format(java.util.Locale.ROOT, "%.1fx", lookSens) + ")";
            case E_LFIRE:   return showLeftFire ? "Tiro Esq.: ON" : "Tiro Esq.: OFF";
            case E_INVY:    return invertY ? "Eixo Y: Inv." : "Eixo Y: Normal";
            case E_RESET:   return "Voltar ao padrão";
            default:        return "Pronto";
        }
    }

    private java.util.List<Object> elements() {
        java.util.ArrayList<Object> l = new java.util.ArrayList<>();
        for (Btn b : btns) if (b.visible) l.add(b);
        l.add(PAD_EL);
        l.add(MOVE_EL);
        return l;
    }

    private void haloOf(Canvas c, Object el) {
        float pad = 1.0f * u;
        if (el == PAD_EL) { c.drawCircle(padX, padY, padR + pad, stroke); return; }
        if (el == MOVE_EL) { c.drawCircle(left.homeX, left.homeY, left.radius + pad, stroke); return; }
        Btn b = (Btn) el;
        c.drawCircle(b.cx, b.cy, b.r + pad, stroke);
    }

    // ---- touch ---------------------------------------------------------------

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (physical) return false;
        int action = e.getActionMasked();
        int idx = e.getActionIndex();
        int pid = e.getPointerId(idx);
        switch (action) {
            case MotionEvent.ACTION_DOWN:
                // Raw panel rate, no batching to vsync: lower look latency.
                requestUnbufferedDispatch(e);
                down(pid, e.getX(idx), e.getY(idx));
                break;
            case MotionEvent.ACTION_POINTER_DOWN:
                down(pid, e.getX(idx), e.getY(idx));
                break;
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    moved(e.getPointerId(i), e.getX(i), e.getY(i));
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                up(pid);
                break;
            case MotionEvent.ACTION_CANCEL:
                eyePointer = -1; ui.removeCallbacks(eyeHeld);
                dragPointer = -1;
                releaseAll();
                break;
        }
        send();
        invalidate();
        return true;
    }

    private void down(int pid, float x, float y) {
        if (eyePointer < 0 && eye.hit(x, y, 1.35f)) {
            eyePointer = pid; eyeLong = false;
            ui.removeCallbacks(eyeHeld);
            ui.postDelayed(eyeHeld, EDIT_PRESS_MS);
            return;
        }
        if (editing) { editDown(pid, x, y); return; }
        if (hidden) return;

        // 1. Compact D-pad (top-left).
        if (padPointer < 0 && inPad(x, y)) {
            padPointer = pid;
            padMove(x, y);
            return;
        }

        // 2. Buttons (generous 1.18x hit slop for reliable thumb taps).
        for (Btn b : btns) {
            if (b.pointer < 0 && b.hit(x, y, 1.18f)) {
                b.pointer = pid;
                b.dragX = x; b.dragY = y;
                b.dragActive = false;
                recomputePressed();
                performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                return;
            }
        }

        // 3. Entire free left half -> floating movement stick.
        if (left.pointer < 0 && left.zone.contains(x, y)) {
            left.pointer = pid;
            left.cx = clamp(x, left.minX, left.maxX);
            left.cy = clamp(y, left.minY, left.maxY);
            left.kx = x; left.ky = y;
            left.ax = left.ay = 0;
            left.normX = left.normY = left.mag = 0f;
            return;
        }

        // 4. Entire free right half -> direct FPS camera look.
        if (lookPointer < 0 && lookZone.contains(x, y)) {
            lookPointer = pid;
            lookX = x; lookY = y;
        }
    }

    private void pushLookDelta(float dx, float dy) {
        if (!attached || editing || lookFull <= 0f) return;
        if (dx == 0f && dy == 0f) return;
        float sy = invertY ? -dy : dy;
        // Direct look: every bit of travel counts (no minimum step), in layout
        // units x sensitivity; the stick gets the same motion as a rate.
        nativeLookRaw(dx / u * lookSens, sy / u * lookSens);
        nativeLookDelta(dx / lookFull, sy / lookFull);
    }

    private void lookRelease() {
        lookPointer = -1;
        if (attached) nativeLookCancel();
    }

    private void moved(int pid, float x, float y) {
        if (editing) { editMove(pid, x, y); return; }
        if (pid == left.pointer) { left.move(x, y); return; }
        if (pid == lookPointer) {
            float dx = x - lookX, dy = y - lookY;
            lookX = x; lookY = y;
            pushLookDelta(dx, dy);
            return;
        }
        if (pid == padPointer) { padMove(x, y); return; }

        // Check buttons held by this pointer:
        // - Aim-drag buttons (Right Fire R1, Aim R3, Alt L1) seamlessly steer
        //   the camera as the thumb drags, just like CoD Mobile / PUBG Mobile!
        // - Face buttons (✕/○/□/△) still allow quick slide-between-buttons.
        for (Btn b : btns) {
            if (b.pointer != pid) continue;
            if (b.aimDrag) {
                float dx = x - b.dragX, dy = y - b.dragY;
                if (!b.dragActive) {
                    if (dx * dx + dy * dy >= aimDragSlop * aimDragSlop) {
                        b.dragActive = true;
                        b.dragX = x; b.dragY = y;
                    }
                } else {
                    b.dragX = x; b.dragY = y;
                    if (lookPointer < 0) pushLookDelta(dx, dy);
                }
                return;
            }
            if (b == btnA || b == btnB || b == btnX || b == btnY) {
                Btn[] faces = { btnA, btnB, btnX, btnY };
                for (Btn other : faces) {
                    if (other != b && other.pointer < 0 && other.hit(x, y, 1.0f)) {
                        b.release();
                        other.pointer = pid;
                        other.dragX = x; other.dragY = y;
                        recomputePressed();
                        return;
                    }
                }
            }
            return;
        }
    }

    private void up(int pid) {
        if (pid == eyePointer) {
            eyePointer = -1;
            ui.removeCallbacks(eyeHeld);
            if (!eyeLong) {
                if (editing) leaveEdit();
                else {
                    hidden = !hidden;
                    prefs.edit().putBoolean("hidden", hidden).apply();
                    if (hidden) releaseAll();
                    performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                }
            }
            return;
        }
        if (editing) { editUp(pid); return; }
        if (pid == left.pointer) left.reset();
        if (pid == lookPointer) lookRelease();
        if (pid == padPointer) { padPointer = -1; padSet(0); }

        boolean hadAimDrag = false;
        boolean changed = false;
        for (Btn b : btns) {
            if (b.pointer == pid) {
                if (b.aimDrag && b.dragActive) hadAimDrag = true;
                b.release();
                changed = true;
            }
        }
        if (changed) recomputePressed();
        if (hadAimDrag && lookPointer < 0 && attached) nativeLookCancel();
    }

    private boolean inPad(float x, float y) {
        float dx = x - padX, dy = y - padY;
        return dx * dx + dy * dy <= (padR * 1.12f) * (padR * 1.12f);
    }

    /** Eight 45-degree sectors with tight neutral centre; thumb keeps pad while held. */
    private void padMove(float x, float y) {
        float dx = x - padX, dy = y - padY;
        int bits = 0;
        float dead = padArm * 0.22f;
        if (dx * dx + dy * dy > dead * dead) {
            final float t = 2.414f;            // tan(67.5 deg)
            float ax = Math.abs(dx), ay = Math.abs(dy);
            if (dx > 0 && ay < t * ax) bits |= 1 << RIGHT;
            if (dx < 0 && ay < t * ax) bits |= 1 << LEFT;
            if (dy > 0 && ax < t * ay) bits |= 1 << DOWN;
            if (dy < 0 && ax < t * ay) bits |= 1 << UP;
        }
        padSet(bits);
    }

    private void padSet(int bits) {
        if (bits == padBits) return;
        if (bits != 0) performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
        padBits = bits;
        recomputePressed();
    }

    private void recomputePressed() {
        int p = padBits;
        for (Btn b : btns) {
            if (b.visible && b.pointer >= 0 && b.bit >= 0) p |= 1 << b.bit;
        }
        pressed = p;
    }

    private void releaseAll() {
        for (Btn b : btns) b.release();
        padPointer = -1; padBits = 0;
        pressed = 0;
        left.reset();
        lookRelease();
        send();
    }

    private void send() {
        if (!attached) return;
        int buttons = pressed & 0x7FFF;
        int l2 = (pressed & (1 << L2)) != 0 ? 32767 : 0;
        int r2 = (pressed & (1 << R2)) != 0 ? 32767 : 0;
        int lx = left.ax, ly = left.ay;
        if (editing) { buttons = 0; l2 = r2 = 0; lx = ly = 0; }
        if (buttons == sentButtons && lx == sentLx && ly == sentLy && l2 == sentL2 && r2 == sentR2) return;
        sentButtons = buttons; sentLx = lx; sentLy = ly; sentL2 = l2; sentR2 = r2;
        nativeState(buttons, lx, ly, 0, 0, l2, r2);
    }

    // ---- layout editor ------------------------------------------------------

    private void enterEdit() {
        releaseAll();
        editing = true;
        hidden = false;
        prefs.edit().putBoolean("hidden", false).apply();
        sel = null;
        dragPointer = -1;
        performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        send();
        invalidate();
    }

    private void leaveEdit() {
        editing = false;
        sel = null;
        dragPointer = -1;
        performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        sentButtons = -1;
        send();
        invalidate();
    }

    private Object elementAt(float x, float y) {
        for (Btn b : btns) if (b.visible && b.hit(x, y, 1.1f)) return b;
        if (inPad(x, y)) return PAD_EL;
        float dx = x - left.homeX, dy = y - left.homeY;
        if (dx * dx + dy * dy <= left.radius * left.radius) return MOVE_EL;
        return null;
    }

    private void editDown(int pid, float x, float y) {
        for (int i = 0; i < edBtns.length; i++)
            if (edBtns[i].hit(x, y, 1.05f)) { editAction(i); return; }
        if (dragPointer >= 0) return;
        Object el = elementAt(x, y);
        sel = el;
        if (el != null) {
            dragPointer = pid; dragX = x; dragY = y; dragMoved = false;
            performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
        }
    }

    private void editMove(int pid, float x, float y) {
        if (pid != dragPointer || sel == null) return;
        float dx = x - dragX, dy = y - dragY;
        dragX = x; dragY = y;
        if (dx == 0f && dy == 0f) return;
        dragMoved = true;
        float w = viewW, h = viewH;
        if (sel == PAD_EL) {
            padX = clamp(padX + dx, 0, w); padY = clamp(padY + dy, 0, h);
        } else if (sel == MOVE_EL) {
            left.homeX = clamp(left.homeX + dx, 0, w);
            left.homeY = clamp(left.homeY + dy, 0, h);
        } else {
            Btn b = (Btn) sel;
            b.cx = clamp(b.cx + dx, 0, w); b.cy = clamp(b.cy + dy, 0, h);
        }
        applySizes();
    }

    private void editUp(int pid) {
        if (pid != dragPointer) return;
        dragPointer = -1;
        if (dragMoved && sel != null) saveEl(sel);
    }

    private static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }

    private void scaleEl(Object el, float k) {
        if (el == PAD_EL) padS = clamp(padS * k, 0.55f, 2.0f);
        else if (el == MOVE_EL) left.s = clamp(left.s * k, 0.55f, 2.0f);
        else { Btn b = (Btn) el; b.s = clamp(b.s * k, 0.55f, 2.0f); }
        saveEl(el);
    }

    private void editAction(int i) {
        performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        SharedPreferences.Editor ed = prefs.edit();
        switch (i) {
            case E_SIZE_DN:
            case E_SIZE_UP: {
                float k = i == E_SIZE_UP ? 1.1f : 1f / 1.1f;
                if (sel != null) scaleEl(sel, k);
                else for (Object el : elements()) scaleEl(el, k);
                break;
            }
            case E_OPA_DN: opacity = Math.max(0x18, opacity - 0x12); ed.putInt("opacity", opacity); break;
            case E_OPA_UP: opacity = Math.min(0xC0, opacity + 0x12); ed.putInt("opacity", opacity); break;
            case E_AIM_DN: lookSens = clamp(lookSens / 1.15f, 0.3f, 3.0f); ed.putFloat("lookSens", lookSens); break;
            case E_AIM_UP: lookSens = clamp(lookSens * 1.15f, 0.3f, 3.0f); ed.putFloat("lookSens", lookSens); break;
            case E_LFIRE:
                showLeftFire = !showLeftFire;
                btnFireL.visible = showLeftFire;
                if (!showLeftFire && sel == btnFireL) sel = null;
                ed.putBoolean("showLeftFire", showLeftFire);
                break;
            case E_INVY:
                invertY = !invertY;
                ed.putBoolean("invertY", invertY);
                break;
            case E_RESET: {
                for (String k : prefs.getAll().keySet()) if (k.startsWith("L_")) ed.remove(k);
                ed.remove("opacity").remove("lookSens").remove("showLeftFire").remove("invertY");
                ed.putInt("layoutVer", LAYOUT_VER);
                ed.apply();
                ed = null;
                opacity = OPACITY_DEF; lookSens = 1.0f; showLeftFire = true; invertY = false;
                btnFireL.visible = true;
                sel = null;
                defaultLayout(viewW, viewH);
                break;
            }
            default: leaveEdit(); break;
        }
        if (ed != null) ed.apply();
        applySizes();
        invalidate();
    }
}
