from typing import Callable, TypedDict

__version__ = "0.2"

# ---------------------------------------------------------------------------
# Sicherheit: Vorbedingungs-Checks (kein harter DSI-Halt aus Python)
# ---------------------------------------------------------------------------
# Statt einen CPU-Fault abzufangen (fragil), prüfen die Wrapper VOR dem libogc-
# Aufruf die Voraussetzungen und werfen sonst eine abfangbare Exception:
#   * WPAD-Daten/-Events (WPAD_Data/IR/Orientation/GForce/Accel/Expansion,
#     WPAD_ReadEvent/Flush/ReadPending/SetEventBufs): WPAD muss initialisiert
#     (WPAD_Init) und auf dem Kanal ein Controller verbunden sein (WPAD_Probe)
#     -> sonst RuntimeError; ungültiger Kanal -> ValueError.
#   * AUDIO_InitDMA: AUDIO muss initialisiert sein (AUDIO_Init) und Adresse/Länge
#     müssen in gültigem RAM + 32-Byte-aligned sein -> sonst ValueError.
#   * c_run / rendering_adopt: Adressen werden gegen gültigen RAM (MEM1/MEM2)
#     geprüft -> ValueError bei ungültig.
# Hinweis: c_run ruft eine BELIEBIGE Adresse auf und ist prinzipbedingt
# "unsafe by design" — eine gültige Adresse ohne gültigen Code kann weiterhin
# abstürzen. Nur mit vertrauenswürdigen Funktionszeigern verwenden.
# ---------------------------------------------------------------------------

# Screen dimensions (pixels) set at module init based on detected TV mode.
width: int
height: int

# --------------- Low-level C call ---------------
def c_run(func_addr: int, *args: int | bytes | bytearray) -> int:
    """Call the C function at address ``func_addr`` with up to 8 arguments and
    return its result (the value in r3) as an int.

    Each argument is either an int (passed verbatim as a 32-bit word / address)
    or a bytes/bytearray object (a pointer to its buffer is passed).

    Uses the PowerPC EABI register convention (r3..r10); float/double args,
    struct-by-value args, more than 8 args, and 64-bit/float return values are
    NOT supported."""
    ...

# --------------- Button constants ---------------
WPAD_BUTTON_2: int
WPAD_BUTTON_1: int
WPAD_BUTTON_B: int
WPAD_BUTTON_A: int
WPAD_BUTTON_MINUS: int
WPAD_BUTTON_HOME: int
WPAD_BUTTON_LEFT: int
WPAD_BUTTON_RIGHT: int
WPAD_BUTTON_DOWN: int
WPAD_BUTTON_UP: int
WPAD_BUTTON_PLUS: int

WPAD_NUNCHUK_BUTTON_Z: int
WPAD_NUNCHUK_BUTTON_C: int

WPAD_CLASSIC_BUTTON_UP: int
WPAD_CLASSIC_BUTTON_LEFT: int
WPAD_CLASSIC_BUTTON_ZR: int
WPAD_CLASSIC_BUTTON_X: int
WPAD_CLASSIC_BUTTON_A: int
WPAD_CLASSIC_BUTTON_Y: int
WPAD_CLASSIC_BUTTON_B: int
WPAD_CLASSIC_BUTTON_ZL: int
WPAD_CLASSIC_BUTTON_FULL_R: int
WPAD_CLASSIC_BUTTON_PLUS: int
WPAD_CLASSIC_BUTTON_HOME: int
WPAD_CLASSIC_BUTTON_MINUS: int
WPAD_CLASSIC_BUTTON_FULL_L: int
WPAD_CLASSIC_BUTTON_DOWN: int
WPAD_CLASSIC_BUTTON_RIGHT: int

WPAD_GUITAR_HERO_3_BUTTON_STRUM_UP: int
WPAD_GUITAR_HERO_3_BUTTON_YELLOW: int
WPAD_GUITAR_HERO_3_BUTTON_GREEN: int
WPAD_GUITAR_HERO_3_BUTTON_BLUE: int
WPAD_GUITAR_HERO_3_BUTTON_RED: int
WPAD_GUITAR_HERO_3_BUTTON_ORANGE: int
WPAD_GUITAR_HERO_3_BUTTON_PLUS: int
WPAD_GUITAR_HERO_3_BUTTON_MINUS: int
WPAD_GUITAR_HERO_3_BUTTON_STRUM_DOWN: int

WPAD_DATA_BUTTONS: int
WPAD_THRESH_DEFAULT_BUTTONS: int
WPAD_CHAN_ALL: int
WPAD_CHAN_0: int
WPAD_CHAN_1: int
WPAD_CHAN_2: int
WPAD_CHAN_3: int
WPAD_BALANCE_BOARD: int
WPAD_MAX_WIIMOTES: int

# --------------- GameCube controller (PAD) constants ---------------
PAD_BUTTON_LEFT: int
PAD_BUTTON_RIGHT: int
PAD_BUTTON_DOWN: int
PAD_BUTTON_UP: int
PAD_TRIGGER_Z: int
PAD_TRIGGER_R: int
PAD_TRIGGER_L: int
PAD_BUTTON_A: int
PAD_BUTTON_B: int
PAD_BUTTON_X: int
PAD_BUTTON_Y: int
PAD_BUTTON_MENU: int
PAD_BUTTON_START: int
PAD_CHAN_ALL: int
PAD_CHAN0: int
PAD_CHAN1: int
PAD_CHAN2: int
PAD_CHAN3: int
PAD_CHANMAX: int

# --------------- Filesystem ---------------

def fatInitDefault() -> int:
    """Mount the SD card (and USB). Returns 0 on failure, non-zero on success."""
    ...

def remove(path: str) -> int:
    """Delete a file at *path*. Returns 0 on success, -1 on error."""
    ...

def read_file(path: str) -> bytes:
    """Read the entire file at *path* and return its contents as bytes."""
    ...

def write_file(path: str, data: bytes | bytearray | str) -> int:
    """Write *data* to *path* (binary mode). Returns the number of bytes written."""
    ...

# --------------- Video / timing ---------------

def VIDEO_WaitVSync() -> None:
    """Block until the next vertical sync interrupt (one frame, ~16.7 ms at 60 Hz)."""
    ...

def usleep(microseconds: int) -> None:
    """Sleep for the given number of microseconds."""
    ...

# --------------- Terminal / rendering init ---------------

def init() -> None:
    """Initialize everything at once: WPAD, PAD, network thread, mount sd/usb and Video."""
    ...

def net_init() -> None:
    """Initialize the network thread."""
    ...

def terminal_init() -> None:
    """Initialize the debug text console (terminal_print mode, no GX)."""
    ...

def rendering_init() -> None:
    """Initialize GX hardware rendering with triple-buffering. Required before draw_*, png_show_*, render_text."""
    ...

def gutil_prepare() -> None:
    """Set the GX state required before calling CavEX's gutil_* functions
    (gutil_text / gutil_texquad) via c_run.

    draw_rect/render_text leave the vertex descriptor with TEX0 = GX_NONE and
    NumTexGens = 0. CavEX's gfx_draw_quads uses GX_VTXFMT2 with a texcoord, so
    without this reset the GP desyncs and the next update() hangs in
    GX_DrawDone. This sets: full vertex descriptor (POS/CLR0/TEX0 = DIRECT),
    VTXFMT2 format (S16 / RGBA8 / U16 frac 8), TEV MODULATE + TexCoordGen,
    orthographic projection with z-range -256..256, blending on, depth test off.
    Call once before a batch of gutil_* calls each frame."""
    ...

def rendering_adopt(mode_ptr: int, fb_ptr: int, empty_q: int = 0) -> None:
    """Adopt a host-initialized rendering context instead of calling rendering_init().

    For use when this module runs as an overlay under a host (e.g. ffCavEX) that
    has already set up VIDEO, framebuffers and GX. Sets the module's internal
    graphics globals to the host's values so drawing works without re-initializing
    hardware (which would conflict with the host).

    Args:
        mode_ptr: pointer value of the host's GXRModeObj* (host global: screenMode).
        fb_ptr:   pointer value of the host's current back buffer (host global: frame).
                  Must be non-zero.
        empty_q:  host's frame_empty message-queue handle, or 0 (default) to let the
                  host perform the flip -- recommended, avoids VSync conflicts.

    Note:
        Do NOT also call rendering_init() -- that would re-run GX_Init and break the
        host's FIFO. Use either rendering_init() (standalone) or rendering_adopt()
        (as overlay), never both.
    """
    ...

# --------------- Main loop ---------------

def WPAD_ScanPads() -> None:
    """Read all Wiimote button states into the internal buffer for this frame.
    Must be called before WPAD_ButtonsDown/Up/Held return current values."""
    ...

def set_screen_size(w: int, h: int) -> None:
    """Set a logical screen resolution with automatic letterboxing.

    All subsequent draw_rect / draw_circle / png_show / render_text coordinates
    are interpreted in the logical w×h space and scaled to the physical display
    (802×460 or whatever the TV reports) with black bars to preserve aspect ratio.

    Example — snake field 480×480 centred on the Wii screen::

        wiitools.set_screen_size(480, 480)
        # now (0,0)-(480,480) fills a 460×460 region centred horizontally

    Pass (0, 0) to revert to the native physical resolution."""
    ...

def render_update() -> None:
    """Flush the GX framebuffer and wait for VSync — without scanning pads.
    Use when you handle WPAD_ScanPads() yourself at a different point in the loop."""
    ...

def update() -> None:
    """Call WPAD_ScanPads() + PAD_ScanPads() then render_update() — the standard one-call-per-frame shortcut."""
    ...

def input_update() -> None:
    """Scan the input state (WPAD_ScanPads() + PAD_ScanPads()) WITHOUT rendering — everything
    update() does except the framebuffer flush. Counterpart to render_update() (render only).
    Use when you want to refresh button/stick state without advancing a frame."""
    ...

# --------------- PNG image management ---------------

def png_load(path: str) -> tuple[int, int]:
    """Load a PNG from the SD card into the slot named '__default__'. Returns (width, height)."""
    ...

def png_load_named(path: str, name: str) -> tuple[int, int]:
    """Load a PNG from the SD card and store it under *name*. Returns (width, height)."""
    ...

def png_load_embedded() -> tuple[int, int]:
    """Decode the PNG linked as *test_png* symbol into '__default__'. Returns (width, height)."""
    ...

def png_load_embedded_named(name: str) -> tuple[int, int]:
    """Decode the PNG linked as *test_png* symbol and store it under *name*. Returns (width, height)."""
    ...

def png_use(name: str) -> None:
    """Select a previously loaded PNG by *name* as the active image for subsequent png_* calls."""
    ...

def png_info() -> tuple[int, int] | None:
    """Return (width, height) of the active PNG, or None if none is loaded."""
    ...

def png_show(x: int, y: int) -> None:
    """Blit the active PNG at screen position (x, y) at its original size."""
    ...

def png_show_region(sx: int, sy: int, sw: int, sh: int, dx: int, dy: int) -> None:
    """Blit a sub-region (sx, sy, sw, sh) of the active PNG to screen position (dx, dy)."""
    ...

def png_show_region_scaled(sx: int, sy: int, sw: int, sh: int,
                           dx: int, dy: int, dw: int, dh: int) -> None:
    """Blit a sub-region of the active PNG to a scaled destination rectangle on screen."""
    ...

def png_show_scaled(dx: int, dy: int, dw: int, dh: int) -> None:
    """Blit the entire active PNG scaled to the destination rectangle (dx, dy, dw, dh)."""
    ...

def png_show_fullscreen() -> None:
    """Stretch the active PNG to fill the entire framebuffer."""
    ...

def png(screen_x: int, screen_y: int,
        image_x: int, image_y: int, image_width: int, image_height: int,
        screen_width: int, screen_height: int) -> None:
    """Generic blit: draw a region of the active PNG scaled to an arbitrary screen rectangle."""
    ...

def png_quad(x1: float, y1: float, x2: float, y2: float,
             x3: float, y3: float, x4: float, y4: float,
             image_x: int, image_y: int, image_width: int, image_height: int) -> None:
    """Draw a region of the active PNG mapped onto an arbitrary quadrilateral (GX mode only)."""
    ...

def png_save(path: str) -> int:
    """Encode the active PNG as a PNG file and write it to *path*. Returns 0 on success."""
    ...

def png_unload() -> None:
    """Free the active PNG from memory and deselect it."""
    ...

def png_unload_all() -> None:
    """Free all loaded PNG images from memory."""
    ...

# --------------- Shape drawing (GX, requires rendering_init) ---------------

def draw_rect(x: int, y: int, width: int, height: int,
              rgba: tuple[int, int, int, int], angle_deg: float) -> None:
    """Draw a filled, optionally rotated rectangle. *rgba* is (r, g, b, a) 0-255 each."""
    ...

def draw_circle(x: int, y: int, radius: int,
                rgba: tuple[int, int, int, int]) -> None:
    """Draw a filled circle centred at (x, y). *rgba* is (r, g, b, a) 0-255 each."""
    ...

def draw_oval(x: int, y: int, width: int, height: int,
              rgba: tuple[int, int, int, int], angle_deg: float) -> None:
    """Draw a filled, optionally rotated ellipse inside the bounding box (x, y, width, height)."""
    ...

def render_text(x: int, y: int, text: str, size: int, shadow: int,
                rgba: tuple[int, int, int, int], angle_deg: float) -> None:
    """Render bitmap text using the 8×8 font. *size* is the pixel scale factor; *shadow* adds a drop shadow."""
    ...

def text_length(text: str, size: int) -> int:
    """Return the pixel width of *text* rendered at the given scale factor."""
    ...

# --------------- Wiimote / Wii Remote (WPAD) ---------------

def WPAD_Init() -> int:
    """Initialize the Wiimote subsystem. Called automatically at module import."""
    ...

def WPAD_ButtonsDown(button: int, chan: int) -> int:
    """Return 1 if *button* was just pressed this frame on *chan* (use WPAD_CHAN_ALL for any controller)."""
    ...

def WPAD_ButtonsUp(button: int, chan: int) -> int:
    """Return 1 if *button* was just released this frame on *chan*."""
    ...

def WPAD_ButtonsHeld(button: int, chan: int) -> int:
    """Return 1 if *button* is currently held on *chan*."""
    ...

class WPADState:
    """Named-tuple snapshot of all button states. Fields are True/False.
    Returned by WPAD_ButtonsDown_all / WPAD_ButtonsUp_all / WPAD_ButtonsHeld_all.

    Example:
        s = WPAD_ButtonsDown_all(WPAD_CHAN_0)
        if s.WPAD_BUTTON_A: ...
    """
    WPAD_BUTTON_2:             bool
    WPAD_BUTTON_1:             bool
    WPAD_BUTTON_B:             bool
    WPAD_BUTTON_A:             bool
    WPAD_BUTTON_MINUS:         bool
    WPAD_BUTTON_HOME:          bool
    WPAD_BUTTON_LEFT:          bool
    WPAD_BUTTON_RIGHT:         bool
    WPAD_BUTTON_DOWN:          bool
    WPAD_BUTTON_UP:            bool
    WPAD_BUTTON_PLUS:          bool
    WPAD_NUNCHUK_BUTTON_Z:     bool
    WPAD_NUNCHUK_BUTTON_C:     bool
    WPAD_CLASSIC_BUTTON_UP:    bool
    WPAD_CLASSIC_BUTTON_LEFT:  bool
    WPAD_CLASSIC_BUTTON_ZR:    bool
    WPAD_CLASSIC_BUTTON_X:     bool
    WPAD_CLASSIC_BUTTON_A:     bool
    WPAD_CLASSIC_BUTTON_Y:     bool
    WPAD_CLASSIC_BUTTON_B:     bool
    WPAD_CLASSIC_BUTTON_ZL:    bool
    WPAD_CLASSIC_BUTTON_FULL_R:bool
    WPAD_CLASSIC_BUTTON_PLUS:  bool
    WPAD_CLASSIC_BUTTON_HOME:  bool
    WPAD_CLASSIC_BUTTON_MINUS: bool
    WPAD_CLASSIC_BUTTON_FULL_L:bool
    WPAD_CLASSIC_BUTTON_DOWN:  bool
    WPAD_CLASSIC_BUTTON_RIGHT: bool
    buttons_raw:               int

def WPAD_ButtonsDown_all(chan: int) -> WPADState:
    """Return a WPADState with True for every button just pressed this frame on *chan*."""
    ...

def WPAD_ButtonsUp_all(chan: int) -> WPADState:
    """Return a WPADState with True for every button just released this frame on *chan*."""
    ...

def WPAD_ButtonsHeld_all(chan: int) -> WPADState:
    """Return a WPADState with True for every button currently held on *chan*."""
    ...

def WPAD_ControlSpeaker(chan: int, enable: int) -> int:
    """Enable (1) or disable (0) the Wiimote speaker on *chan*."""
    ...

def WPAD_ReadEvent(chan: int) -> tuple[int, bytes]:
    """Read one queued event from *chan*. Returns (ret_code, raw_WPADData_bytes).
    Note: the raw bytes are returned as-is; use WPAD_Data for a parsed dict."""
    ...

def WPAD_DroppedEvents(chan: int) -> int:
    """Return the number of dropped events on *chan* since the last call."""
    ...

def WPAD_Flush(chan: int) -> int:
    """Flush the event queue for *chan*."""
    ...

def WPAD_ReadPending(chan: int) -> int:
    """Return the number of pending events for *chan* (no Python callback support)."""
    ...

def WPAD_SetDataFormat(chan: int, fmt: int) -> int:
    """Set the data format for *chan* (e.g. WPAD_FMT_BTNS_ACC_IR)."""
    ...

def WPAD_SetMotionPlus(chan: int, enable: int) -> int:
    """Enable (1) or disable (0) the MotionPlus extension on *chan*."""
    ...

def WPAD_SetVRes(chan: int, xres: int, yres: int) -> int:
    """Set the IR virtual screen resolution for *chan*."""
    ...

def WPAD_GetStatus() -> int:
    """Return the global WPAD status bitmask."""
    ...

def WPAD_Probe(chan: int) -> tuple[int, int]:
    """Probe *chan* for a connected controller. Returns (ret_code, controller_type)."""
    ...

def WPAD_SetEventBufs(chan: int, cnt: int) -> int:
    """Assign *cnt* internal event buffers (1..8) to *chan*."""
    ...

def WPAD_Disconnect(chan: int) -> int:
    """Disconnect the Wiimote on *chan*."""
    ...

def WPAD_IsSpeakerEnabled(chan: int) -> int:
    """Return 1 if the speaker is enabled on *chan*, 0 otherwise."""
    ...

def WPAD_SendStreamData(chan: int, data_bytes: bytes) -> int:
    """Send raw PCM stream data to the Wiimote speaker on *chan*."""
    ...

def WPAD_Shutdown() -> None:
    """Shut down the WPAD subsystem and disconnect all controllers."""
    ...

def WPAD_SetIdleTimeout(seconds: int) -> None:
    """Set the idle timeout in seconds before a Wiimote auto-disconnects."""
    ...

def WPAD_SetPowerButtonCallback(enable: int) -> None:
    """Enable (1) or disable (0) the internal power-button callback."""
    ...

def WPAD_SetBatteryDeadCallback(enable: int) -> None:
    """Enable (1) or disable (0) the internal battery-dead callback."""
    ...

def WPAD_GetPowerButtonEvent() -> int:
    """Return and clear the channel number of the last power-button event (-999 = none)."""
    ...

def WPAD_GetBatteryDeadEvent() -> int:
    """Return and clear the channel number of the last battery-dead event (-999 = none)."""
    ...

def WPAD_Rumble(chan: int, status: int) -> int:
    """Start (1) or stop (0) rumble on *chan*."""
    ...

def WPAD_SetIdleThresholds(chan: int, btns: int, ir: int,
                           accel: int, js: int, wb: int, mp: int) -> int:
    """Set per-channel idle-detection thresholds for buttons, IR, accel, joystick, balance board, and MotionPlus."""
    ...

def WPAD_EncodeData(flag: int, pcm_bytes: bytes, out_len: int) -> tuple[bytes, bytes]:
    """Encode raw s16 PCM samples for the Wiimote speaker. Returns (status_bytes, encoded_bytes)."""
    ...

class WPADNunchukDict(TypedDict):
    """Dict returned by WPAD_Expansion() for a Nunchuk."""
    type:   str                       # "nunchuk"
    btns:   int                       # button bitmask (WPAD_NUNCHUK_BUTTON_*)
    js_x:   float                     # raw joystick X position
    js_y:   float                     # raw joystick Y position
    orient: tuple[float, float, float]  # roll, pitch, yaw in degrees
    gforce: tuple[float, float, float]  # x, y, z g-forces
    accel:  tuple[int, int, int]        # raw accelerometer x, y, z

class WPADClassicDict(TypedDict):
    """Dict returned by WPAD_Expansion() for a Classic Controller."""
    type:       str    # "classic"
    btns:       int    # button bitmask (WPAD_CLASSIC_BUTTON_*)
    ljs_x:      float  # left joystick X
    ljs_y:      float  # left joystick Y
    rjs_x:      float  # right joystick X
    rjs_y:      float  # right joystick Y
    l_shoulder: float  # left shoulder (0.0–1.0)
    r_shoulder: float  # right shoulder (0.0–1.0)

class WPADGuitarDict(TypedDict):
    """Dict returned by WPAD_Expansion() for a Guitar Hero 3 controller."""
    type:   str    # "guitar"
    btns:   int    # button bitmask (WPAD_GUITAR_HERO_3_BUTTON_*)
    whammy: float  # whammy bar (0.0–1.0)
    js_x:   float  # joystick X
    js_y:   float  # joystick Y

class WPADUnknownDict(TypedDict):
    """Dict returned by WPAD_Expansion() for an unrecognised expansion."""
    type: str    # "unknown"
    raw:  bytes  # raw expansion_t bytes

class WPADIRDict(TypedDict):
    """IR pointer position dict returned inside WPADDataDict and by WPAD_IR()."""
    valid:    int    # 1 if the bounded position is valid
    x:        float  # bounded X coordinate (0..screen width)
    y:        float  # bounded Y coordinate (0..screen height)
    ax:       float  # raw X coordinate
    ay:       float  # raw Y coordinate
    angle:    float  # angle of the Wiimote to the sensor bar (degrees)
    distance: float  # pixel width of the sensor bar
    z:        float  # calculated distance in metres

class WPADDataDict(TypedDict):
    """Dict returned by WPAD_Data()."""
    err:          int
    data_present: int
    battery_level: int
    btns_h:       int   # buttons held
    btns_l:       int   # buttons released this frame
    btns_d:       int   # buttons pressed this frame
    btns_u:       int   # buttons up this frame
    ir:           WPADIRDict
    orient:       tuple[float, float, float, float, float]  # roll, pitch, yaw, a_roll, a_pitch
    gforce:       tuple[float, float, float]                # x, y, z g-forces
    accel:        tuple[int, int, int]                      # raw accelerometer x, y, z
    expansion:    WPADNunchukDict | WPADClassicDict | WPADGuitarDict | WPADUnknownDict | None

def WPAD_Data(chan: int) -> WPADDataDict | None:
    """Return a structured dict of WPADData for *chan*, or None if unavailable.
    Fields: err, data_present, battery_level, btns_h/l/d/u (int bitmasks),
    ir (dict with valid/x/y/ax/ay/angle/distance/z),
    orient (roll, pitch, yaw, a_roll, a_pitch),
    gforce (x, y, z), accel (x, y, z), expansion (typed dict or None)."""
    ...

def WPAD_BatteryLevel(chan: int) -> int:
    """Return the battery level (0-4) for *chan*."""
    ...

def WPAD_IR(chan: int) -> WPADIRDict:
    """Return IR pointer data for *chan* as a dict.
    Keys: valid (int), x, y, ax, ay, angle, distance, z (all float)."""
    ...

def WPAD_Orientation(chan: int) -> tuple[float, float, float, float, float]:
    """Return orientation for *chan* as (roll, pitch, yaw, a_roll, a_pitch) in degrees.
    Smoothed values range -180..180. a_roll and a_pitch are absolute/unsmoothed."""
    ...

def WPAD_GForce(chan: int) -> tuple[float, float, float]:
    """Return gravity forces for *chan* as (x, y, z) floats (in g units)."""
    ...

def WPAD_Accel(chan: int) -> tuple[int, int, int]:
    """Return raw accelerometer readings for *chan* as (x, y, z) unsigned ints."""
    ...

def WPAD_Expansion(chan: int) -> WPADNunchukDict | WPADClassicDict | WPADGuitarDict | WPADUnknownDict | None:
    """Return expansion controller data for *chan* as a typed dict, or None if no expansion is attached.

    The ``type`` key identifies the device:
    - ``None``        — no expansion (WPAD_EXP_NONE)
    - ``"nunchuk"``   — Nunchuk: btns, js_x, js_y, orient, gforce, accel
    - ``"classic"``   — Classic Controller: btns, ljs_x, ljs_y, rjs_x, rjs_y, l_shoulder, r_shoulder
    - ``"guitar"``    — Guitar Hero 3: btns, whammy, js_x, js_y
    - ``"unknown"``   — Balance Board or unrecognised device: raw bytes
    """
    ...

# --------------- GameCube controller (PAD) ---------------

def PAD_Init() -> int:
    """Initialize the GameCube controller subsystem."""
    ...

def PAD_Sync() -> int:
    """Wait for the PAD driver to synchronize with the hardware."""
    ...

def PAD_ScanPads() -> int:
    """Read all connected GameCube controllers into an internal buffer."""
    ...

class PADStatusDict(TypedDict):
    """Dict returned per channel by PAD_Read() and PAD_Clamp(). All fields are ints."""
    button:    int
    stickX:    int
    stickY:    int
    substickX: int
    substickY: int
    triggerL:  int
    triggerR:  int
    analogA:   int
    analogB:   int
    err:       int

def PAD_Read() -> tuple[int, list[PADStatusDict]]:
    """Read PADStatus for all 4 channels.
    Returns (connected_mask, [chan0_dict, chan1_dict, chan2_dict, chan3_dict]).
    Each dict has keys: button, stickX, stickY, substickX, substickY,
    triggerL, triggerR, analogA, analogB, err."""
    ...

def PAD_Reset(mask: int) -> int:
    """Reset the controllers indicated by the channel bitmask *mask*."""
    ...

def PAD_Recalibrate(mask: int) -> int:
    """Recalibrate the controllers indicated by the channel bitmask *mask*."""
    ...

def PAD_Clamp() -> list[PADStatusDict]:
    """Clamp all PADStatus values to valid ranges.
    Returns [chan0_dict, chan1_dict, chan2_dict, chan3_dict] with same keys as PAD_Read()."""
    ...

def PAD_ControlMotor(chan: int, cmd: int) -> None:
    """Control the rumble motor on GameCube controller *chan*."""
    ...

def PAD_SetSpec(spec: int) -> None:
    """Set the PAD hardware specification version."""
    ...

def PAD_ButtonsUp(button: int, chan: int) -> int:
    """Return 1 if *button* was just released on *chan* (chan < 0 = any controller)."""
    ...

def PAD_ButtonsDown(button: int, chan: int) -> int:
    """Return 1 if *button* was just pressed on *chan* (chan < 0 = any controller)."""
    ...

def PAD_ButtonsHeld(button: int, chan: int) -> int:
    """Return 1 if *button* is currently held on *chan* (chan < 0 = any controller)."""
    ...

def PAD_StickX(pad: int) -> int:
    """Return the main analog stick X value (-128..127) for *pad*."""
    ...

def PAD_StickY(pad: int) -> int:
    """Return the main analog stick Y value (-128..127) for *pad*."""
    ...

def PAD_SubStickX(pad: int) -> int:
    """Return the C-stick X value (-128..127) for *pad*."""
    ...

def PAD_SubStickY(pad: int) -> int:
    """Return the C-stick Y value (-128..127) for *pad*."""
    ...

def PAD_TriggerL(pad: int) -> int:
    """Return the left analog trigger value (0..255) for *pad*."""
    ...

def PAD_TriggerR(pad: int) -> int:
    """Return the right analog trigger value (0..255) for *pad*."""
    ...

# --------------- Off-screen surfaces ---------------
#
# Workflow (pygame analogy):
#   surf = pygame.Surface((w, h))        → surface_new("name", w, h)
#   surf.fill((r,g,b,a))                 → surface_fill("name", (r,g,b,a))
#   pygame.draw.rect(surf, ...)          → surface_set_target("name"); draw_rect(...)
#   font.render → surf.blit(text, pos)   → render_text(x, y, ...)  [while target active]
#   surf.blit(other_surf, pos)           → surface_blit("other", "name", x, y)
#   surface_clear_target()               # back to screen
#   screen.blit(surf, (x, y))           → blit("name", x, y)
#
# All draw_*, render_text, and png_show* calls are automatically redirected
# into the active surface when surface_set_target() is active.

def surface_new(name: str, width: int, height: int) -> tuple[int, int]:
    """Create a blank transparent RGBA surface.
    *width* and *height* are the size in pixels.
    *name* is the key used to refer to this surface in all other surface_* and blit() calls.
    Returns (width, height) on success."""
    ...

def surface_set_target(name: str) -> None:
    """Redirect all subsequent draw_*, render_text, and png_show* calls into the named surface.
    Call surface_clear_target() to go back to rendering on the screen."""
    ...

def surface_clear_target() -> None:
    """Stop rendering into a surface and restore normal screen rendering."""
    ...

def surface_fill(name: str, rgba: tuple[int, int, int, int]) -> None:
    """Fill the entire surface with a solid colour. *rgba* is (r, g, b, a) 0-255 each."""
    ...

def surface_get_size(name: str) -> tuple[int, int] | None:
    """Return (width, height) of the named surface, or None if it does not exist."""
    ...

def blit(name: str, x: int, y: int) -> None:
    """Draw the named surface to the screen at (x, y).
    Always renders to the screen regardless of any active render target.
    Rebuilds the GX texture automatically so all recent changes are visible."""
    ...

def surface_blit(src: str, dst: str | None, x: int, y: int,
                 sx: int = 0, sy: int = 0,
                 sw: int = -1, sh: int = -1) -> None:
    """Copy (a region of) surface *src* into surface *dst* at position (x, y).
    Pass dst=None to blit into the currently active render target.
    *sx*, *sy*, *sw*, *sh* define the source region (defaults to the full surface)."""
    ...

def surface_get_pixels(name: str) -> bytes:
    """Return the raw RGBA pixel data of *name* as bytes (w*h*4 bytes, row-major)."""
    ...

def surface_set_pixels(name: str, data: bytes | bytearray) -> None:
    """Overwrite the raw RGBA pixel data of *name*. *data* must be exactly w*h*4 bytes."""
    ...

def surface_flip(name: str, flip_x: int, flip_y: int) -> None:
    """Mirror surface *name* in-place. flip_x=1 flips horizontal, flip_y=1 vertical."""
    ...

def surface_rotate_90(src: str, dst: str, times: int) -> tuple[int, int]:
    """Rotate *src* by times×90° into *dst*. 1=90°CW, 2=180°, 3=90°CCW.
    Returns (new_width, new_height)."""
    ...

# --------------- Network / HTTP ---------------

def IsNetReady() -> int:
    """Return 1 when the background net_init() thread has finished, 0 while still initializing."""
    ...

def get_local_ip() -> str:
    """Return the primary local IPv4 address as a string, or '' if unavailable."""
    ...

def curl_request(method: str, url: str, data: bytes | str | None = None,
                 headers: list[str] | tuple[str, ...] | None = None,
                 timeout_ms: int = 30000, verify_peer: int = 0,
                 verify_host: int = 0, follow_redirects: int = 1,
                 user_agent: str | None = None,
                 ca_file: str | None = None) -> dict:
    """Perform an HTTP request with the given *method*.
    Returns a dict with keys: ok, status, body (bytes), headers (bytes), error, url, curl_code."""
    ...

def curl_get(url: str, headers: list[str] | tuple[str, ...] | None = None,
             timeout_ms: int = 30000, verify_peer: int = 0,
             verify_host: int = 0, follow_redirects: int = 1,
             user_agent: str | None = None,
             ca_file: str | None = None) -> dict:
    """Perform an HTTP GET request. Returns the same dict as curl_request."""
    ...

def curl_post(url: str, data: bytes | str,
              headers: list[str] | tuple[str, ...] | None = None,
              timeout_ms: int = 30000, verify_peer: int = 0,
              verify_host: int = 0, follow_redirects: int = 1,
              user_agent: str | None = None,
              ca_file: str | None = None) -> dict:
    """Perform an HTTP POST request with *data* as the body. Returns the same dict as curl_request."""
    ...

def curl_download(url: str, dest_path: str, method: str = "GET",
                  data: bytes | str | None = None,
                  headers: list[str] | tuple[str, ...] | None = None,
                  timeout_ms: int = 30000, verify_peer: int = 0,
                  verify_host: int = 0, follow_redirects: int = 1,
                  user_agent: str | None = None,
                  ca_file: str | None = None,
                  resume: bool = False,
                  progress: Callable[[int, int], object] | None = None,
                  verbose: int = 0) -> dict:
    """Stream an HTTP response body straight to *dest_path* on the SD/USB card.

    Unlike curl_get/curl_post this never buffers the whole body in RAM, so it
    can download files far larger than the Wii heap. The chunks are written to
    disk as they arrive and flushed/synced when the transfer finishes.

    Parameters mirror curl_request (method/data/headers/TLS options) plus:
      * resume:   when True, append to an existing *dest_path* and ask the
                  server to continue from its current size via an HTTP Range
                  request (CURLOPT_RESUME_FROM). When False the file is
                  truncated and written from scratch.
      * progress: optional callable invoked as progress(downloaded, total)
                  during the transfer — e.g. to draw a progress bar and poll
                  input via wiitools.update(). 'downloaded'/'total' are byte
                  counts for the current transfer ('total' may be 0 if the
                  server sends no Content-Length). Return False from the
                  callback to abort the download.

    Returns a dict with keys: ok (bool), status (int), path (str),
    bytes_written (int, bytes written this session), resumed_from (int, byte
    offset the transfer started at), aborted (bool, True if the progress
    callback aborted), error (str), url (str), curl_code (int).
    When verbose is set, a 'verbose' key with the libcurl debug log is added.
    """
    ...

# =============================================================================
#  libogc-Wrapper (ergänzt): CONF (nur lesend), SYS, AUDIO, CON, net-Sockets
#
#  Callbacks (PAD/SYS/AUDIO) laufen im Interrupt-Kontext, daher kein direkter
#  Python-Callback: *_Register/Set...(enable) aktivieren ein internes Trampolin,
#  Python fragt danach den Zähler per *_Get...Event() ab.
# =============================================================================

# ---------------- Socket-/System-Konstanten ----------------
AF_INET: int
PF_INET: int
SOCK_STREAM: int
SOCK_DGRAM: int
IPPROTO_IP: int
IPPROTO_TCP: int
IPPROTO_UDP: int
SOL_SOCKET: int
SO_REUSEADDR: int
TCP_NODELAY: int
POLLIN: int
POLLOUT: int
SYS_RESTART: int
SYS_HOTRESET: int
SYS_SHUTDOWN: int
SYS_RETURNTOMENU: int
SYS_POWEROFF: int
SYS_POWEROFF_STANDBY: int
SYS_POWEROFF_IDLE: int

# ---------------- CONF (Wii-Systemeinstellungen, nur lesend) ----------------
def CONF_Init() -> int: ...
def CONF_GetLength(name: str) -> int: ...
def CONF_GetType(name: str) -> int: ...
def CONF_Get(name: str) -> bytes:
    """Raw-Wert eines SYSCONF-Eintrags als bytes."""
    ...
def CONF_GetShutdownMode() -> int: ...
def CONF_GetIdleLedMode() -> int: ...
def CONF_GetProgressiveScan() -> int: ...
def CONF_GetEuRGB60() -> int: ...
def CONF_GetIRSensitivity() -> int: ...
def CONF_GetSensorBarPosition() -> int: ...
def CONF_GetPadSpeakerVolume() -> int: ...
def CONF_GetPadMotorMode() -> int: ...
def CONF_GetSoundMode() -> int:
    """0=Mono, 1=Stereo, 2=Surround."""
    ...
def CONF_GetLanguage() -> int: ...
def CONF_GetScreenSaverMode() -> int: ...
def CONF_GetAspectRatio() -> int:
    """0 = 4:3, 1 = 16:9."""
    ...
def CONF_GetEULA() -> int: ...
def CONF_GetWiiConnect24() -> int: ...
def CONF_GetRegion() -> int: ...
def CONF_GetArea() -> int: ...
def CONF_GetVideo() -> int: ...
def CONF_GetCounterBias() -> int: ...
def CONF_GetDisplayOffsetH() -> int: ...
def CONF_GetNickName() -> str:
    """Konsolen-Spitzname (aus SYSCONF, UTF-16 dekodiert)."""
    ...
def CONF_GetParentalPassword() -> str | None:
    """Parental-control password, or None if none is configured."""
    ...
def CONF_GetParentalAnswer() -> str | None:
    """Parental-control secret answer, or None if none is configured."""
    ...
def CONF_GetPadDevices() -> int:
    """Anzahl registrierter Wiimotes/Geräte."""
    ...

# ---------------- SYS (System) ----------------
def SYS_Time() -> int:
    """Wii-Timebase-Ticks."""
    ...
def SYS_ResetButtonDown() -> int: ...
def SYS_GetHollywoodRevision() -> int: ...
def SYS_GetCounterBias() -> int: ...
def SYS_SetCounterBias(bias: int) -> None: ...
def SYS_GetDisplayOffsetH() -> int: ...
def SYS_SetDisplayOffsetH(offset: int) -> None: ...
def SYS_GetEuRGB60() -> int: ...
def SYS_SetEuRGB60(enable: int) -> None: ...
def SYS_GetLanguage() -> int: ...
def SYS_SetLanguage(lang: int) -> None: ...
def SYS_GetProgressiveScan() -> int: ...
def SYS_SetProgressiveScan(enable: int) -> None: ...
def SYS_GetSoundMode() -> int: ...
def SYS_SetSoundMode(mode: int) -> None: ...
def SYS_GetVideoMode() -> int: ...
def SYS_SetVideoMode(mode: int) -> None: ...
def SYS_GetWirelessID(chan: int) -> int: ...
def SYS_SetWirelessID(chan: int, id: int) -> None: ...
def SYS_GetGBSMode() -> int: ...
def SYS_SetGBSMode(mode: int) -> None: ...
def SYS_GetFontEncoding() -> int: ...
def SYS_GetArena1Size() -> int:
    """Freier MEM1-Arena-Speicher in Bytes."""
    ...
def SYS_GetArena2Size() -> int:
    """Freier MEM2-Arena-Speicher in Bytes."""
    ...
def mem_free() -> dict:
    """Real reusable free memory. The newlib heap grows from MEM1 seamlessly
    into MEM2; freed blocks go to the malloc free-list (not back to the arena),
    so SYS_GetArena2Size() alone is misleading. Returns a dict with keys:
    'usable' (total reusable = freelist+arena1+arena2), 'freelist' (mallinfo
    fordblks), 'arena1' (unclaimed MEM1), 'arena2' (unclaimed MEM2),
    'arena_used' (uordblks), 'arena_total' (claimed heap)."""
    ...
def SYS_STDIO_Report(enable: bool) -> None: ...
def SYS_Report(msg: str) -> None:
    """Nachricht ins Systemlog (Dolphin-Konsole) schreiben."""
    ...
def SYS_ResetSystem(reset: int, code: int = 0, force_menu: bool = False) -> None:
    """z.B. SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0) oder SYS_POWEROFF."""
    ...
def SYS_SetPowerCallback(enable: bool) -> None:
    """Power-Knopf-Ereignisse aktivieren; danach mit SYS_GetPowerEvent() pollen."""
    ...
def SYS_GetPowerEvent() -> int:
    """Anzahl der Power-Knopf-Ereignisse seit dem letzten Abruf (setzt Zähler zurück)."""
    ...
def SYS_SetResetCallback(enable: bool) -> None:
    """Reset-Knopf-Ereignisse aktivieren; danach mit SYS_GetResetEvent() pollen."""
    ...
def SYS_GetResetEvent() -> int: ...
def SYS_CreateAlarm() -> int:
    """Alarm-Handle anlegen."""
    ...
def SYS_SetAlarm(handle: int, seconds: float) -> int:
    """Einzel-Alarm nach *seconds* Sekunden; auslösen mit SYS_GetAlarmEvent() pollen."""
    ...
def SYS_SetPeriodicAlarm(handle: int, start_s: float, period_s: float) -> int: ...
def SYS_RemoveAlarm(handle: int) -> int: ...
def SYS_CancelAlarm(handle: int) -> int: ...
def SYS_GetAlarmEvent() -> int:
    """Anzahl ausgelöster Alarme seit dem letzten Abruf (setzt Zähler zurück)."""
    ...

# ---------------- AUDIO (nur DMA/DSP; Stream-API ist GameCube-only) ----------------
def AUDIO_Init() -> None: ...
def AUDIO_InitDMA(startaddr: int, len: int) -> None: ...
def AUDIO_StartDMA() -> None: ...
def AUDIO_StopDMA() -> None: ...
def AUDIO_GetDMAEnableFlag() -> int: ...
def AUDIO_GetDMABytesLeft() -> int: ...
def AUDIO_GetDMALength() -> int: ...
def AUDIO_GetDMAStartAddr() -> int: ...
def AUDIO_SetDSPSampleRate(rate: int) -> None: ...
def AUDIO_GetDSPSampleRate() -> int: ...
def AUDIO_RegisterDMACallback(enable: bool) -> None:
    """DMA-Callback aktivieren; danach mit AUDIO_GetDMAEvent() pollen."""
    ...
def AUDIO_GetDMAEvent() -> int: ...
def audio_play_tone(freq: float = 440.0, ms: int = 500, volume: int = 8000) -> None:
    """Einen Sinuston ausgeben (48 kHz, 16-bit Stereo) via AI-DMA.
    Blockierend: erzeugt den Puffer, spielt ab, wartet *ms* und stoppt.
    ms wird auf 1..3000 begrenzt, volume auf 0..32767. Kümmert sich selbst um
    AUDIO_Init und den 32-Byte-ausgerichteten DMA-Puffer."""
    ...

# ---------------- CON (Konsole) ----------------
def CON_GetMetrics() -> tuple[int, int]:
    """(cols, rows) der aktuellen Textkonsole."""
    ...
def CON_GetPosition() -> tuple[int, int]:
    """(col, row) der aktuellen Cursorposition."""
    ...
def CON_EnableGecko(channel: int, safe: bool = False) -> None: ...

# ---------------- PAD Sampling-Callback ----------------
def PAD_SetSamplingCallback(enable: bool) -> None:
    """Sampling-Callback aktivieren; danach mit PAD_GetSamplingEvent() pollen."""
    ...
def PAD_GetSamplingEvent() -> int: ...

# ---------------- Netzwerk / Sockets (Pythonisch) ----------------
def net_init() -> None:
    """Netzwerk-Thread initialisieren (asynchron; mit IsNetReady() pollen)."""
    ...
def net_get_status() -> int: ...
def net_deinit() -> None: ...
def net_wc24cleanup() -> None: ...
def net_gethostip() -> str:
    """Eigene IPv4-Adresse als String."""
    ...
def net_get_mac_address() -> str:
    """MAC-Adresse als 'aa:bb:cc:dd:ee:ff'."""
    ...
def net_gethostbyname(name: str) -> str | None:
    """DNS-Auflösung -> erste IPv4 als String, oder None."""
    ...
def inet_addr(ip: str) -> int: ...
def inet_aton(ip: str) -> int | None: ...
def inet_ntoa(addr: int) -> str: ...
def if_config(use_dhcp: bool = True, retries: int = 20) -> dict | int:
    """Netzwerk konfigurieren. Erfolg -> dict{'ip','netmask','gateway'}, Fehler -> int < 0. retries nur bei LIBOGC=1 aktiv."""
    ...
def net_socket(domain: int = ..., type: int = ..., proto: int = 0) -> int:
    """Socket erstellen (Default AF_INET/SOCK_STREAM) -> fd."""
    ...
def net_bind(fd: int, ip: str, port: int) -> int:
    """*ip* = '' bindet an alle Adressen (INADDR_ANY)."""
    ...
def net_connect(fd: int, ip: str, port: int) -> int: ...
def net_listen(fd: int, backlog: int = 5) -> int: ...
def net_accept(fd: int) -> tuple[int, str | None, int]:
    """(neuer_fd, peer_ip, peer_port). Bei Fehler ist neuer_fd < 0."""
    ...
def net_close(fd: int) -> int: ...
def net_shutdown(fd: int, how: int) -> int: ...
def net_send(fd: int, data: bytes, flags: int = 0) -> int: ...
def net_write(fd: int, data: bytes) -> int: ...
def net_sendto(fd: int, data: bytes, ip: str, port: int, flags: int = 0) -> int: ...
def net_recv(fd: int, maxlen: int, flags: int = 0) -> bytes | int:
    """Empfangene bytes, oder int < 0 bei Fehler."""
    ...
def net_read(fd: int, maxlen: int) -> bytes | int: ...
def net_recvfrom(fd: int, maxlen: int, flags: int = 0) -> tuple[bytes | None, str | None, int]:
    """(data, peer_ip, peer_port)."""
    ...
def net_getsockname(fd: int) -> tuple[str, int] | None: ...
def net_setsockopt(fd: int, level: int, optname: int, value: int) -> int: ...
# net_getsockopt gibt es im Wii-libogc nicht (nur net_setsockopt)
def net_fcntl(fd: int, cmd: int, flags: int) -> int: ...
def net_ioctl(fd: int, cmd: int, arg: int = 0) -> int: ...
def net_poll(fds: list[tuple[int, int]], timeout_ms: int) -> list[tuple[int, int]]:
    """Eingabe: [(fd, events), ...]  ->  Ausgabe: [(fd, revents), ...]."""
    ...

# --------------- ELF program launcher (dlfcn/wii_spawn.c) ---------------
# Run a PPC-ELF *program* (a -fPIC -shared object exporting main, built like the
# .so modules) on its own LWP thread.  The thread's stdio (printf/puts/fgets...)
# is redirected to in-memory ring buffers; exit()/abort() end only that thread.
# All calls are non-blocking - pump them from a Python thread (see
# Modules/_wii_proc.py).  Raw write(1, ...) / read(0, ...) are NOT redirected.
def elf_start(path: str, argv: list[str] | tuple[str, ...]) -> int:
    """Load *path* and run ``main(argc, argv)`` on a new thread. Returns a small
    integer handle. Raises OSError if loading fails (message from the loader,
    e.g. an unresolved symbol) or too many programs are running."""
    ...

def elf_stdin_write(handle: int, data: bytes) -> int:
    """Non-blocking stdin feed. Returns the bytes accepted (0 = buffer full,
    retry later) or -1 if the program closed its stdin."""
    ...

def elf_stdin_close(handle: int) -> None:
    """Signal EOF on the program's stdin."""
    ...

def elf_read(handle: int, fd: int, n: int = 4096) -> bytes | None:
    """Non-blocking read of stdout (fd=1) or stderr (fd=2). ``b""`` means
    nothing available yet, ``None`` means end of stream."""
    ...

def elf_poll(handle: int) -> int | None:
    """Exit status once main() has returned, otherwise None."""
    ...

def elf_free(handle: int) -> None:
    """Join the thread and release the program. OSError if still running."""
    ...

def elf_kill(handle: int, force: bool = False) -> bool:
    """Kill a running ELF program. ``force=False``: it ends (status 137) the next
    time it touches stdin/stdout/stderr - this also wakes a program that is blocked
    in a read or in a full stdout buffer. ``force=True`` additionally parks its
    thread (for a pure compute loop without any I/O); its memory and module image
    are leaked and it never runs again. Returns True once it is finished/stopped,
    False if it is still running (retry with force=True after a short grace
    period; may also return False if it is inside a ring-buffer operation)."""
    ...

# --------------- Private address spaces per thread (PowerPC MMU) ---------------
# A window of up to 4096 pages (16 MB) at effective address 0x10000000 is translated
# through our own page table.  Pages get a frame on first touch (reads as zero before).
# A thread attached to a space sees ITS frames there;
# the scheduler reloads the segment register on every thread switch.  Everything
# else (Python objects, heap, stacks) stays shared.  Spaces are small integer ids.
# Not available with libogc2 (no thread-switch callback): ``mmu_available()`` is
# False and the other calls raise OSError(ENOSYS).

def mmu_available() -> bool:
    """True if private address spaces are supported by this libogc."""
    ...

def mmu_space_new(pages: int = 1) -> int:
    """New zero-filled address space of ``pages`` (1..4096) 4 KB pages; returns its id.
    OSError(EMFILE) after 8 spaces."""
    ...

def mmu_space_fork(space: int) -> int:
    """New space holding a copy of every page of ``space`` (the 'fork' primitive).
    On real hardware the pages are shared copy-on-write (a page is copied when either
    side first writes it); in Dolphin, which does not enforce read-only pages, they are
    copied at once.  The result is the same."""
    ...

def mmu_space_free(space: int) -> None:
    """Release a space. OSError(EBUSY) while a thread is still attached to it."""
    ...

def mmu_attach(space: int) -> None:
    """The CALLING thread sees ``space`` at 0x10000000 from now on. Always call
    ``mmu_detach()`` before the thread ends (the scheduler table identifies threads
    by their control block, which is reused)."""
    ...

def mmu_detach() -> None:
    """Calling thread back to the default view. OSError(ENOENT) if not attached."""
    ...

def mmu_current() -> int:
    """Id of the space the calling thread is attached to, or -1."""
    ...

def mmu_read(space: int, offset: int, n: int) -> bytes:
    """Read ``n`` bytes of ``space`` through its physical frames (any thread)."""
    ...

def mmu_write(space: int, offset: int, data: bytes) -> int:
    """Write ``data`` into ``space`` through its physical frames (any thread)."""
    ...

def mmu_ea_read(offset: int, n: int) -> bytes:
    """Read through the effective address: the calling thread's own view.
    OSError(ENXIO) if the thread is not attached, OSError(ERANGE) out of bounds."""
    ...

def mmu_ea_write(offset: int, data: bytes) -> int:
    """Write through the effective address: the calling thread's own view."""
    ...

# --------------- File system information ---------------
def statvfs(path: str | bytes) -> tuple[int, int, int, int, int, int, int, int, int, int, int]:
    """Size/free information of the file system that holds `path` (backs os.statvfs):
    (bsize, frsize, blocks, bfree, bavail, files, ffree, favail, flag, namemax, fsid).
    OSError if the device does not support it."""
    ...

# --------------- Anonymous RAM file ---------------
def memfd_create() -> int:
    """Returns the fd of a new anonymous file that lives in RAM (backs os.memfd_create):
    read/write/lseek/fstat/ftruncate/dup work, grows on demand (malloc), data is freed with
    the last close.  No mmap, no sealing."""
    ...

def eventfd(initval: int, flags: int = 0) -> int:
    """Returns the fd of a new event counter (backs os.eventfd).  write() of 8 bytes adds to the
    64 bit counter, read() of 8 bytes returns it and resets it to 0 (flags & 1 = EFD_SEMAPHORE:
    returns 1 and decrements).  read() blocks while the counter is 0 (flags & 0x800 =
    EFD_NONBLOCK: OSError EAGAIN).  select/poll see it readable while the counter is > 0.
    Native (big endian) byte order, no lseek."""
    ...

# --------------- Pipes ---------------
def pipe() -> tuple[int, int]:
    """Anonymous pipe (backs os.pipe): returns (read_fd, write_fd).  16 KB buffer, blocking
    read/write, end of file once every write descriptor is closed.  Works with select/poll.
    With os.fork() each process holds its own copy of the descriptors."""
    ...

# --------------- Environment ---------------
def putenv(key: str | bytes, value: str | bytes) -> None:
    """Set a libc environment variable (backs os.putenv)."""
    ...

def unsetenv(key: str | bytes) -> None:
    """Remove a libc environment variable (backs os.unsetenv)."""
    ...

# --------------- Real os.fork() (emulated processes) ---------------
# Only in a program linked with the private-data linker script (generated by wiitest/Makefile as build/fork.ld) and
# started through wii_proc_boot(): the window at 0x10000000 then holds Python's data,
# heap and the process stack, and os.fork() duplicates it copy-on-write.  In such a
# program mmu_attach()/mmu_detach() raise OSError(EPERM) and mmu_ea_*() must not be
# used (they would overwrite Python's own data).

def fork_available() -> bool:
    """True if this program runs as an emulated process (os.fork() works)."""
    ...

def fork_ids() -> tuple[int, int]:
    """(pid, ppid) of the calling process; the program itself is pid 1, ppid 0."""
    ...

def fork_wait(pid: int, nohang: bool = False) -> tuple[int, int] | None:
    """Reap a forked child (pid -1: any).  Returns (pid, wait_status), (0, 0) if
    ``nohang`` and no child has finished, or None if the caller has no such child.
    Blocks (with the GIL released) until a child ends."""
    ...

def fork_kill(pid: int, sig: int) -> bool | None:
    """Signal a forked process.  ``sig`` 0 only checks that it exists, SIGKILL stops all
    its threads at once (wait status = the signal number), any other signal is delivered by
    the child's watcher thread: its Python handler runs, or, without one, the process ends
    "by signal" (SIG_DFL; SIGCHLD/SIGCONT/SIGURG/SIGWINCH are ignored).  Returns True, or
    None if ``pid`` is not a forked process (use the normal ``os.kill`` path)."""
    ...

def fork_stats() -> tuple[int, int, int, int]:
    """(cow_breaks, demand_faults, frames_allocated, frames_live) of the page layer."""
    ...

def heap_info() -> tuple[int, int]:
    """(bytes in use, bytes never used yet) of this process's private heap;
    (0, 0) in a program without one."""
    ...

# --------------- Thread helpers (killing runaway sub-interpreter threads) ---------------
def reclaim_interp(interp_id: int) -> int:
    """End a sub-interpreter whose thread(s) had to be force-stopped.

    A parked (``lwp_suspend``) child thread keeps the interpreter's own GIL for
    ever, and ``Py_Finalize()`` would later wait for that GIL and hang the app at
    the end. This parks every OS thread of the interpreter, releases its GIL on the
    holder's behalf and finalizes it with ``Py_EndInterpreter()`` (leftover
    ``threading`` threads are removed too), so nothing is left behind. Returns the
    number of threads parked. After this the ``Interpreter`` object is dead:
    do not call ``close()`` (its ``__del__`` ignores the missing interpreter).
    Raises ValueError for an unknown id, RuntimeError for the caller's own
    interpreter."""
    ...

def lwp_self() -> int:
    """Handle of the calling LWP thread (the ``T...`` id in python-trace.log)."""
    ...

def lwp_set_priority(prio: int) -> None:
    """Set the priority of the CALLING thread (LWP scale 0..127: 127 = highest,
    0 = lowest; internally KThread priority = 127 - prio). Python threads
    (pthread_create) already run at the lowest level, 0; anything higher outranks
    them and a compute loop there starves the whole interpreter (there is no time
    slicing across priorities). ValueError outside 0..127."""
    ...

def lwp_suspend(thread_id: int) -> int:
    """LWP_SuspendThread(): park that thread forever. Last resort to stop a
    runaway sub-interpreter thread; it may leave locks held. Refuses to suspend
    the calling thread (ValueError). Returns the libogc result code."""
    ...

# --------------- Durable trace log (dlfcn/wii_log.c) ---------------
# Each call opens {sd,usb}:/python-trace.log, appends and CLOSES it again. libfat
# only commits to the card on close, so the lines survive an assert, a crash or
# a hang: the last line in the file shows where the program died.  Costs one
# FAT open/write/close per call (a few ms) - log milestones, not inner loops.
# C code uses the same file (spawn milestones, ASSERT/ABORT lines).
def log(msg: str) -> None:
    """Append "[<ms> T<thread>] msg" as one line to the durable trace log."""
    ...

def log_raw(data: str | bytes) -> None:
    """Append *data* unchanged (no timestamp, no newline added)."""
    ...

def log_path() -> str:
    """Path of the trace log in use, or "" before the first successful write."""
    ...
