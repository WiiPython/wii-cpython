import wiitools as w
import sys
import types

# keyword, operator, copyreg, reprlib, warnings, copy sind jetzt frozen
# in libpython3.15.a — kein Stub mehr noetig.

# datetime: C-Modul _datetime unter dem Namen 'datetime' verfuegbar machen
# (wird von _zoneinfo via PyCapsule gebraucht)

w.init()

# --- Tee: alles was geprintet wird landet ZUSAETZLICH in sd:/python-log-crash.log
# Der Wii-Screen ist zu klein/fluechtig; so ist die komplette Ausgabe (inkl.
# pip-Output und Tracebacks) auf der SD nachlesbar.  Pro write() wird geflusht,
# damit bei einem Crash die letzte Zeile sicher auf der SD ist.
class _Tee:
    def __init__(self, term, logf, tag=""):
        self._term = term
        self._logf = logf
        self._tag = tag          # "" = stdout, "ERR " = stderr
        self._buf = ""
    def write(self, s):
        try:
            self._term.write(s)
        except Exception:
            pass
        try:
            self._logf.write(s)
            self._logf.flush()
        except Exception:
            pass
        return len(s)
    def flush(self):
        try:
            self._term.flush()
        except Exception:
            pass
        try:
            self._logf.flush()
        except Exception:
            pass
    def isatty(self):
        return False
    def __getattr__(self, name):
        return getattr(self._term, name)

try:
    # device-aware: sys.prefix == {dev}:/python  ->  {dev}:/python-log-crash.log
    _LOGPATH = sys.prefix + "-log-crash.log"
    _LOGF = open(_LOGPATH, "w")
    sys.stdout = _Tee(sys.stdout, _LOGF)
    sys.stderr = _Tee(sys.stderr, _LOGF, "ERR ")
    w.log("=== test.py started ===")
    print("durable trace log: " + (w.log_path() or "(card not writable)"))
    print("=== log start (tee -> " + _LOGPATH + ") ===")
except Exception as _e:
    print("(tee setup failed: " + repr(_e) + ")")


def _sync_log():
    """Force python-log-crash.log onto the physical SD card.

    libfat only commits written data on close() and fsync() is a no-op stub on
    Wii, so while the interactive menu keeps running the file's contents never
    reach the card.  Closing and reopening (append) flushes libfat's cache; we
    then re-point both tee streams at the fresh handle."""
    global _LOGF
    try:
        _LOGF.close()
        _LOGF = open(_LOGPATH, "a")
        if isinstance(sys.stdout, _Tee):
            sys.stdout._logf = _LOGF
        if isinstance(sys.stderr, _Tee):
            sys.stderr._logf = _LOGF
    except Exception:
        pass

try:
    import _datetime
    sys.modules.setdefault('datetime', _datetime)
except ImportError:
    pass

import runpy
import warnings

# ------------------------------------------------------------------ helpers --

_pass = 0
_fail = 0
_errors = []

# Die WPAD-Roh-Event-API (WPAD_SetEventBufs/Flush/ReadPending/ReadEvent) ist
# jetzt mit Vorbedingungs-Checks abgesichert: ohne initialisiertes WPAD bzw.
# ohne verbundenen Controller gibt es eine saubere Python-Exception statt DSI.
# ABER: bei tatsaechlich verbundenem Controller ruft sie den fragilen libogc-
# Event-Pfad (__wpad_calc_data) auf, der intern crashen kann. Daher hier aus;
# auf echter Hardware mit Wiimote bewusst aktivierbar.
_WPAD_RAW_EVENTS = False


def _log_tb(label):
    """Print the current exception's full traceback.  sys.stdout is tee'd to
    sd:/python-log-crash.log, so this lands both on screen and in the log."""
    try:
        import traceback
        print("\n===== " + str(label) + " =====")
        print(traceback.format_exc())
    except Exception as _e:
        print("  (_log_tb failed: " + repr(_e) + ")")


def ok(name, info=""):
    global _pass
    _pass += 1
    if info != "":
        print("[OK ] " + name + ": " + str(info))
    else:
        print("[OK ] " + name)


def _error_hint(name, msg):
    text = (name + " " + msg).lower()

    if "cannot release un-acquired lock" in text:
        return ("Lock-Freigabe ohne Besitz. Das passiert typischerweise in "
                "threading.Condition/Event/RLock und deutet auf einen Fehler "
                "im Wii-Threading-Pfad hin.")
    if "cannot wait on un-acquired lock" in text:
        return ("Condition.wait() glaubt, dass der aktuelle Thread das Lock "
                "nicht mehr besitzt. Das ist meist ein Besitz-/RLock-Problem.")
    if "timeout waiting for workers" in text:
        return ("Die Worker sind nicht sauber bis zum done-Event gekommen. "
                "Bitte auf die letzten [OK]-Zeilen vor dem Fehler achten.")
    if "tls mismatch" in text:
        return ("threading.local() hat pro Thread keinen stabilen eigenen "
                "Speicher geliefert.")
    if "worker ident == main ident" in text or "nicht eindeutig" in text:
        return ("Die Thread-IDs sehen nicht nach echten, getrennten Threads aus.")
    if "threading import" in text:
        return ("Ein Basis-Modul fuer threading fehlt noch oder wurde nicht "
                "korrekt frozen eingebaut.")
    return ""


def fail(name, err, detail=""):
    global _fail
    _fail += 1
    msg = repr(err)
    print("[ERR] " + name + ": " + msg)
    hint = _error_hint(name, msg)
    if detail:
        print("      " + detail)
    if hint:
        print("      Hinweis: " + hint)
    _errors.append({
        "name": name,
        "msg": msg,
        "detail": detail,
        "hint": hint,
    })


def section(title):
    print("")
    print("=== " + title + " ===")


def wait_a(timeout=6000):
    """Wartet auf A-Knopf (max timeout Frames). Gibt True bei Druck zurueck."""
    for _ in range(timeout):
        w.update()
        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0):
            return True
    return False

wait_a()
# --------------------------------------------------------------- test groups --
def test_builtin_modules():
    modules = [
        "_asyncio",
        "atexit",
        "array",
        "binascii",
        "_bisect",
        "_bz2",
        "cmath",
        "_codecs",
        "_collections",
        "_csv",
        "_datetime",
        "_dbm",
        "_elementtree",
        "errno",
        "faulthandler",
        "fcntl",
        "_functools",
        "gc",
        "_gdbm",
        "grp",
        "hashlib",
        "_heapq",
        "hmac",
        "_interpchannels",
        "_interpqueues",
        "_interpreters",
        "itertools",
        "_json",
        "_locale",
        "_lsprof",
        "_lzma",
        "math",
        "md5",
        "mmap",
        "_opcode",
        "_operator",
        "_pickle",
        "posix",
        "_posixsubprocess",
        "pwd",
        "pyexpat",
        "_queue",
        "_random",
        "readline",
        "_scproxy",
        "select",
        "sha1",
        "sha2",
        "sha3",
        "signal",
        "socket",
        "_ssl",
        "_stat",
        "_statistics",
        "_struct",
        "_suggestions",
        "symtable",
        "_sysconfig",
        "syslog",
        "termios",
        "_thread",
        "time",
        "_tkinter",
        "_tracemalloc",
        "_types",
        "_typing",
        "unicodedata",
        "_uuid",
        "_weakref",
        "_winapi",
        "xxlimited",
        "xxlimited_35",
        "xxsubtype",
        "zlib",
        "_zoneinfo"
    ]

    
    f = open("sd:/out_builtin.txt", "w")

    for mod in modules:
        try:
            __import__(mod)
            f.write("OK: %s\n" % mod)
        except Exception as e:
            f.write("FEHLT: %s - %s\n" % (mod, e))

    f.close()

    """for mod in modules:
        try:
            __import__(mod)
        except Exception as e:
            print("FEHLT:", mod, "-", e)
"""

def test_frozen_modules():
    import _imp

    frozen = set(_imp._frozen_module_names())

    modules = [
        "importlib._bootstrap",
        "importlib._bootstrap_external",
        "zipimport",
        "abc",
        "codecs",
        "io",
        "_collections_abc",
        "_sitebuiltins",
        # NOTE: _genericpath / _stat / _osx_support / __phello__.spam.ham are NOT
        # frozen even on standard CPython (wrong names / macOS-only / missing demo
        # submodule) -- removed so the check reflects reality.
        "genericpath",
        "posixpath",
        "ntpath",
        "os",
        "site",
        "stat",
        "importlib.util",
        "importlib.machinery",
        "runpy",
        "__hello__",
        "__hello_alias__",
        "__phello__",
        "__phello__.ham",
        "__phello__.spam",
    ]

    for module in modules:
        if module not in frozen:
            print("FEHLT:", module)


def test_constants():
    section("Konstanten & Version")
    try:
        ok("__version__", w.__version__)
    except Exception as e:
        fail("__version__", e)
    try:
        ok("width",  w.width)
        ok("height", w.height)
    except Exception as e:
        fail("width/height", e)
    pairs = [
        ("WPAD_BUTTON_A",     w.WPAD_BUTTON_A),
        ("WPAD_BUTTON_B",     w.WPAD_BUTTON_B),
        ("WPAD_BUTTON_1",     w.WPAD_BUTTON_1),
        ("WPAD_BUTTON_2",     w.WPAD_BUTTON_2),
        ("WPAD_BUTTON_HOME",  w.WPAD_BUTTON_HOME),
        ("WPAD_BUTTON_PLUS",  w.WPAD_BUTTON_PLUS),
        ("WPAD_BUTTON_MINUS", w.WPAD_BUTTON_MINUS),
        ("WPAD_BUTTON_UP",    w.WPAD_BUTTON_UP),
        ("WPAD_BUTTON_DOWN",  w.WPAD_BUTTON_DOWN),
        ("WPAD_BUTTON_LEFT",  w.WPAD_BUTTON_LEFT),
        ("WPAD_BUTTON_RIGHT", w.WPAD_BUTTON_RIGHT),
        ("WPAD_NUNCHUK_BUTTON_Z", w.WPAD_NUNCHUK_BUTTON_Z),
        ("WPAD_NUNCHUK_BUTTON_C", w.WPAD_NUNCHUK_BUTTON_C),
        ("WPAD_CLASSIC_BUTTON_A", w.WPAD_CLASSIC_BUTTON_A),
        ("WPAD_CLASSIC_BUTTON_B", w.WPAD_CLASSIC_BUTTON_B),
        ("WPAD_CHAN_0",        w.WPAD_CHAN_0),
        ("WPAD_CHAN_ALL",      w.WPAD_CHAN_ALL),
        ("WPAD_MAX_WIIMOTES", w.WPAD_MAX_WIIMOTES),
    ]
    for name, val in pairs:
        ok(name, val)


def test_video():
    section("Video / Timing")
    try:
        w.VIDEO_WaitVSync()
        ok("VIDEO_WaitVSync")
    except Exception as e:
        fail("VIDEO_WaitVSync", e)
    try:
        w.usleep(10000)
        ok("usleep(10000)")
    except Exception as e:
        fail("usleep", e)


def test_filesystem(): 
    
    section("Filesystem (fatInitDefault / write_file / read_file / remove)")
    try:
        r = w.fatInitDefault()
        ok("fatInitDefault", r)
    except Exception as e:
        fail("fatInitDefault", e)
        return
    return
    path = "sd:/wiitools_selftest_tmp.bin"
    data = b"wiitools test 0123456789\n"

    try:
        n = w.write_file(path, data)
        ok("write_file", n)
    except Exception as e:
        fail("write_file", e)
        return

    try:
        got = w.read_file(path)
        if got == data:
            ok("read_file (Inhalt korrekt)", len(got))
        else:
            fail("read_file Inhalt falsch", repr(got[:32]))
    except Exception as e:
        fail("read_file", e)

    try:
        r = w.remove(path)
        ok("remove", r)
    except Exception as e:
        fail("remove", e)

    try:
        w.read_file(path)
        fail("read_file nach remove (sollte Exception)", "kein Fehler")
    except OSError:
        ok("read_file nach remove wirft OSError")
    except Exception as e:
        fail("read_file nach remove unerwarteter Fehler", e)


def test_wpad():
    section("WPAD (Wiimote)")

    try:
        r = w.WPAD_GetStatus()
        ok("WPAD_GetStatus", r)
    except Exception as e:
        fail("WPAD_GetStatus", e)

    try:
        r, t = w.WPAD_Probe(0)
        ok("WPAD_Probe(0)", "ret=" + str(r) + " type=" + str(t))
    except Exception as e:
        fail("WPAD_Probe", e)

    try:
        ok("WPAD_BatteryLevel(0)", w.WPAD_BatteryLevel(0))
    except Exception as e:
        fail("WPAD_BatteryLevel", e)

    try:
        w.WPAD_SetIdleTimeout(300)
        ok("WPAD_SetIdleTimeout(300)")
    except Exception as e:
        fail("WPAD_SetIdleTimeout", e)

    try:
        w.WPAD_SetPowerButtonCallback(1)
        ok("WPAD_SetPowerButtonCallback(1)")
    except Exception as e:
        fail("WPAD_SetPowerButtonCallback", e)

    try:
        w.WPAD_SetBatteryDeadCallback(1)
        ok("WPAD_SetBatteryDeadCallback(1)")
    except Exception as e:
        fail("WPAD_SetBatteryDeadCallback", e)

    try:
        ok("WPAD_GetPowerButtonEvent", w.WPAD_GetPowerButtonEvent())
    except Exception as e:
        fail("WPAD_GetPowerButtonEvent", e)

    try:
        ok("WPAD_GetBatteryDeadEvent", w.WPAD_GetBatteryDeadEvent())
    except Exception as e:
        fail("WPAD_GetBatteryDeadEvent", e)

    try:
        ok("WPAD_DroppedEvents(0)", w.WPAD_DroppedEvents(0))
    except Exception as e:
        fail("WPAD_DroppedEvents", e)

    if _WPAD_RAW_EVENTS:
        try:
            ok("WPAD_SetEventBufs(0, 4)", w.WPAD_SetEventBufs(0, 4))
        except Exception as e:
            fail("WPAD_SetEventBufs", e)
        try:
            ok("WPAD_Flush(0)", w.WPAD_Flush(0))
        except Exception as e:
            fail("WPAD_Flush", e)
        try:
            ok("WPAD_ReadPending(0)", w.WPAD_ReadPending(0))
        except Exception as e:
            fail("WPAD_ReadPending", e)
    else:
        print("[--] WPAD Roh-Event-API uebersprungen (_WPAD_RAW_EVENTS=False)")

    try:
        ok("WPAD_SetDataFormat(0,0)", w.WPAD_SetDataFormat(0, 0))
    except Exception as e:
        fail("WPAD_SetDataFormat", e)

    try:
        ok("WPAD_SetVRes(0,640,480)", w.WPAD_SetVRes(0, 640, 480))
    except Exception as e:
        fail("WPAD_SetVRes", e)

    try:
        ok("WPAD_SetIdleThresholds", w.WPAD_SetIdleThresholds(0, 40, 10, 10, 10, 10, 10))
    except Exception as e:
        fail("WPAD_SetIdleThresholds", e)

    try:
        ok("WPAD_IsSpeakerEnabled(0)", w.WPAD_IsSpeakerEnabled(0))
    except Exception as e:
        fail("WPAD_IsSpeakerEnabled", e)

    try:
        ok("WPAD_ControlSpeaker(0,0)", w.WPAD_ControlSpeaker(0, 0))
    except Exception as e:
        fail("WPAD_ControlSpeaker", e)

    if _WPAD_RAW_EVENTS:
        try:
            ret, raw = w.WPAD_ReadEvent(0)
            ok("WPAD_ReadEvent(0)", "ret=" + str(ret) + " raw=" + str(len(raw)) + "B")
        except Exception as e:
            fail("WPAD_ReadEvent", e)

    try:
        raw = w.WPAD_IR(0)
        ok("WPAD_IR(0)", str(len(raw)) + "B")
    except Exception as e:
        fail("WPAD_IR", e)

    try:
        raw = w.WPAD_Orientation(0)
        ok("WPAD_Orientation(0)", str(len(raw)) + "B")
    except Exception as e:
        fail("WPAD_Orientation", e)

    try:
        raw = w.WPAD_GForce(0)
        ok("WPAD_GForce(0)", str(len(raw)) + "B")
    except Exception as e:
        fail("WPAD_GForce", e)

    try:
        raw = w.WPAD_Accel(0)
        ok("WPAD_Accel(0)", str(len(raw)) + "B")
    except Exception as e:
        fail("WPAD_Accel", e)

    try:
        # WPAD_Expansion returns None (no expansion controller) or a dict with a
        # 'type' key -- NOT bytes, so don't call len() on it.
        exp = w.WPAD_Expansion(0)
        if exp is None:
            ok("WPAD_Expansion(0)", "None (kein Expansion-Controller)")
        else:
            ok("WPAD_Expansion(0)", "type=" + str(exp.get("type")))
    except Exception as e:
        fail("WPAD_Expansion", e)

    try:
        d = w.WPAD_Data(0)
        if d is None:
            ok("WPAD_Data(0)", "None (kein Controller)")
        else:
            ok("WPAD_Data(0)", str(len(d)) + "B")
    except Exception as e:
        fail("WPAD_Data", e)

    try:
        w.update()
        ok("WPAD_ButtonsDown(A,0)", w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0))
        ok("WPAD_ButtonsUp(A,0)",   w.WPAD_ButtonsUp(w.WPAD_BUTTON_A,   0))
        ok("WPAD_ButtonsHeld(A,0)", w.WPAD_ButtonsHeld(w.WPAD_BUTTON_A, 0))
    except Exception as e:
        fail("WPAD_Buttons*", e)

    try:
        ok("WPAD_Rumble(0,1)", w.WPAD_Rumble(0, 1))
        w.usleep(200000)
        ok("WPAD_Rumble(0,0)", w.WPAD_Rumble(0, 0))
    except Exception as e:
        fail("WPAD_Rumble", e)

    try:
        ok("WPAD_SetMotionPlus(0,0)", w.WPAD_SetMotionPlus(0, 0))
    except Exception as e:
        fail("WPAD_SetMotionPlus", e)

    try:
        pcm = bytes(40)  # 20 x s16 Nullen
        status, enc = w.WPAD_EncodeData(0, pcm, 20)
        ok("WPAD_EncodeData", "status=" + str(len(status)) + "B enc=" + str(len(enc)) + "B")
    except Exception as e:
        fail("WPAD_EncodeData", e)

    # Init/Scan erneut (idempotent) + *_all-Zustaende
    try:
        ok("WPAD_Init", w.WPAD_Init())
        ok("WPAD_ScanPads", w.WPAD_ScanPads())
    except Exception as e:
        fail("WPAD_Init/ScanPads", e)
    try:
        st = w.WPAD_ButtonsDown_all(0)
        ok("WPAD_ButtonsDown_all(0)", "WPADState mit " + str(len(st)) + " Feldern")
        w.WPAD_ButtonsUp_all(0)
        w.WPAD_ButtonsHeld_all(0)
        ok("WPAD_ButtonsUp_all/Held_all(0)")
    except Exception as e:
        fail("WPAD_Buttons*_all", e)
    # SendStreamData nur bei verbundenem Controller (sonst sauberer Fehler)
    try:
        r, t = w.WPAD_Probe(0)
        if r == 0:
            ok("WPAD_SendStreamData", w.WPAD_SendStreamData(0, bytes(20)))
        else:
            print("[--] WPAD_SendStreamData uebersprungen (kein Controller)")
    except Exception as e:
        fail("WPAD_SendStreamData", e)


def test_pad():
    section("PAD (GameCube-Controller)")
    try:
        ok("PAD_Init", w.PAD_Init())
    except Exception as e:
        fail("PAD_Init", e)
        return

    try:
        ok("PAD_Sync",     w.PAD_Sync())
        ok("PAD_ScanPads", w.PAD_ScanPads())
    except Exception as e:
        fail("PAD_Sync/ScanPads", e)

    try:
        ret, raw = w.PAD_Read()
        ok("PAD_Read", "ret=" + str(ret) + " raw=" + str(len(raw)) + "B")
    except Exception as e:
        fail("PAD_Read", e)

    try:
        raw = w.PAD_Clamp()
        ok("PAD_Clamp", str(len(raw)) + "B")
    except Exception as e:
        fail("PAD_Clamp", e)

    try:
        ok("PAD_StickX(0)",    w.PAD_StickX(0))
        ok("PAD_StickY(0)",    w.PAD_StickY(0))
        ok("PAD_SubStickX(0)", w.PAD_SubStickX(0))
        ok("PAD_SubStickY(0)", w.PAD_SubStickY(0))
        ok("PAD_TriggerL(0)",  w.PAD_TriggerL(0))
        ok("PAD_TriggerR(0)",  w.PAD_TriggerR(0))
    except Exception as e:
        fail("PAD_Stick*/Trigger*", e)

    try:
        ok("PAD_ButtonsDown(1,0)",  w.PAD_ButtonsDown(0x0001, 0))
        ok("PAD_ButtonsUp(1,0)",    w.PAD_ButtonsUp(0x0001, 0))
        ok("PAD_ButtonsHeld(1,0)",  w.PAD_ButtonsHeld(0x0001, 0))
    except Exception as e:
        fail("PAD_Buttons*", e)

    try:
        ok("PAD_Reset(0)",          w.PAD_Reset(0))
        ok("PAD_Recalibrate(mask)", w.PAD_Recalibrate(0xF0000000))
    except Exception as e:
        fail("PAD_Reset/Recalibrate", e)

    try:
        w.PAD_SetSpec(0)
        ok("PAD_SetSpec(0)")
    except Exception as e:
        fail("PAD_SetSpec", e)

    try:
        w.PAD_ControlMotor(0, 0)
        ok("PAD_ControlMotor(0,0)")
    except Exception as e:
        fail("PAD_ControlMotor", e)


def test_sys_power_reset():
    section("SYS Power / Reset (Ereignis-Abfrage)")

    # Direkte Zustandsabfrage - kein Callback noetig
    try:
        ok("SYS_ResetButtonDown", w.SYS_ResetButtonDown())
    except Exception as e:
        fail("SYS_ResetButtonDown", e)

    try:
        ok("SYS_Time", w.SYS_Time())
    except Exception as e:
        fail("SYS_Time", e)

    # Callback-Trampoline aktivieren
    try:
        w.SYS_SetPowerCallback(True)
        ok("SYS_SetPowerCallback(True)")
    except Exception as e:
        fail("SYS_SetPowerCallback", e)
    try:
        w.SYS_SetResetCallback(True)
        ok("SYS_SetResetCallback(True)")
    except Exception as e:
        fail("SYS_SetResetCallback", e)

    # Zaehler frisch abholen (sollten 0 sein)
    try:
        ok("SYS_GetPowerEvent (init)", w.SYS_GetPowerEvent())
        ok("SYS_GetResetEvent (init)", w.SYS_GetResetEvent())
    except Exception as e:
        fail("SYS_Get*Event", e)

    # Interaktiv: ~8s auf POWER/RESET lauschen.
    # Es wird NICHT ausgeschaltet/resettet - nur erkannt und gemeldet.
    print("")
    print("Druecke am Wii: POWER oder RESET")
    print("(Test schaltet NICHT ab)   A = beenden")
    seen_power = 0
    seen_reset = 0
    for _ in range(480):          # ~8 s bei 60 fps
        w.update()
        p = w.SYS_GetPowerEvent()
        r = w.SYS_GetResetEvent()
        if p:
            seen_power += p
            print("  -> POWER erkannt (" + str(seen_power) + ")")
        if r:
            seen_reset += r
            print("  -> RESET erkannt (" + str(seen_reset) + ")")
        if w.SYS_ResetButtonDown():
            print("  -> RESET-Knopf wird gehalten")
        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0):
            break

    ok("Power-Ereignisse gesamt", seen_power)
    ok("Reset-Ereignisse gesamt", seen_reset)

    # Callbacks wieder deaktivieren
    try:
        w.SYS_SetPowerCallback(False)
        w.SYS_SetResetCallback(False)
        ok("Callbacks deaktiviert")
    except Exception as e:
        fail("SYS_Set*Callback(False)", e)


def test_conf():
    section("CONF (Wii-Systemeinstellungen, nur lesend)")
    try:
        ok("CONF_Init", w.CONF_Init())
    except Exception as e:
        fail("CONF_Init", e)
    getters = [
        ("CONF_GetShutdownMode",     w.CONF_GetShutdownMode),
        ("CONF_GetIdleLedMode",      w.CONF_GetIdleLedMode),
        ("CONF_GetProgressiveScan",  w.CONF_GetProgressiveScan),
        ("CONF_GetEuRGB60",          w.CONF_GetEuRGB60),
        ("CONF_GetIRSensitivity",    w.CONF_GetIRSensitivity),
        ("CONF_GetSensorBarPosition",w.CONF_GetSensorBarPosition),
        ("CONF_GetPadSpeakerVolume", w.CONF_GetPadSpeakerVolume),
        ("CONF_GetPadMotorMode",     w.CONF_GetPadMotorMode),
        ("CONF_GetSoundMode",        w.CONF_GetSoundMode),
        ("CONF_GetLanguage",         w.CONF_GetLanguage),
        ("CONF_GetScreenSaverMode",  w.CONF_GetScreenSaverMode),
        ("CONF_GetAspectRatio",      w.CONF_GetAspectRatio),
        ("CONF_GetEULA",             w.CONF_GetEULA),
        ("CONF_GetWiiConnect24",     w.CONF_GetWiiConnect24),
        ("CONF_GetRegion",           w.CONF_GetRegion),
        ("CONF_GetArea",             w.CONF_GetArea),
        ("CONF_GetVideo",            w.CONF_GetVideo),
        ("CONF_GetCounterBias",      w.CONF_GetCounterBias),
        ("CONF_GetDisplayOffsetH",   w.CONF_GetDisplayOffsetH),
        ("CONF_GetPadDevices",       w.CONF_GetPadDevices),
    ]
    for name, fn in getters:
        try:
            ok(name, fn())
        except Exception as e:
            fail(name, e)
    try:
        ok("CONF_GetNickName", repr(w.CONF_GetNickName()))
    except Exception as e:
        fail("CONF_GetNickName", e)
    # Parental password/answer return None when unset (fresh Wii / Dolphin).
    try:
        ok("CONF_GetParentalPassword", repr(w.CONF_GetParentalPassword()))
    except Exception as e:
        fail("CONF_GetParentalPassword", e)
    try:
        ok("CONF_GetParentalAnswer", repr(w.CONF_GetParentalAnswer()))
    except Exception as e:
        fail("CONF_GetParentalAnswer", e)
    # generischer Zugriff auf einen SYSCONF-Eintrag
    try:
        ok("CONF_GetLength(IPL.LNG)", w.CONF_GetLength("IPL.LNG"))
        ok("CONF_GetType(IPL.LNG)",   w.CONF_GetType("IPL.LNG"))
        ok("CONF_Get(IPL.LNG)",       str(len(w.CONF_Get("IPL.LNG"))) + "B")
    except Exception as e:
        fail("CONF_Get*", e)


def test_sys():
    section("SYS (Info + Einstellungen, ohne Reset/Poweroff)")
    # --- reine Getter ---
    for name, fn in [
        ("SYS_Time",                 w.SYS_Time),
        ("SYS_ResetButtonDown",      w.SYS_ResetButtonDown),
        ("SYS_GetHollywoodRevision", w.SYS_GetHollywoodRevision),
        ("SYS_GetCounterBias",       w.SYS_GetCounterBias),
        ("SYS_GetDisplayOffsetH",    w.SYS_GetDisplayOffsetH),
        ("SYS_GetEuRGB60",           w.SYS_GetEuRGB60),
        ("SYS_GetLanguage",          w.SYS_GetLanguage),
        ("SYS_GetProgressiveScan",   w.SYS_GetProgressiveScan),
        ("SYS_GetSoundMode",         w.SYS_GetSoundMode),
        ("SYS_GetVideoMode",         w.SYS_GetVideoMode),
        ("SYS_GetGBSMode",           w.SYS_GetGBSMode),
        ("SYS_GetFontEncoding",      w.SYS_GetFontEncoding),
        ("SYS_GetArena1Size",        w.SYS_GetArena1Size),
        ("SYS_GetArena2Size",        w.SYS_GetArena2Size),
        ("SYS_GetWirelessID(0)",     lambda: w.SYS_GetWirelessID(0)),
    ]:
        try:
            ok(name, fn())
        except Exception as e:
            fail(name, e)

    # --- Setter NUR als Identitaet: liest Wert und schreibt ihn zurueck ---
    #     -> aendert nichts an der Konsole
    print("  (Setter schreiben nur den gelesenen Wert zurueck)")
    try:
        w.SYS_SetCounterBias(w.SYS_GetCounterBias())
        w.SYS_SetDisplayOffsetH(w.SYS_GetDisplayOffsetH())
        w.SYS_SetEuRGB60(w.SYS_GetEuRGB60())
        w.SYS_SetLanguage(w.SYS_GetLanguage())
        w.SYS_SetProgressiveScan(w.SYS_GetProgressiveScan())
        w.SYS_SetSoundMode(w.SYS_GetSoundMode())
        w.SYS_SetVideoMode(w.SYS_GetVideoMode())
        w.SYS_SetGBSMode(w.SYS_GetGBSMode())
        w.SYS_SetWirelessID(0, w.SYS_GetWirelessID(0))
        ok("SYS_Set* (identity, keine Aenderung)")
    except Exception as e:
        fail("SYS_Set* (identity)", e)

    try:
        w.SYS_Report("wiitools test_sys: SYS_Report ok")
        ok("SYS_Report")
    except Exception as e:
        fail("SYS_Report", e)

    # --- Alarm: 0.2s einmalig, auf Ausloesung warten ---
    try:
        h = w.SYS_CreateAlarm()
        ok("SYS_CreateAlarm", h)
        w.SYS_GetAlarmEvent()          # Zaehler leeren
        w.SYS_SetAlarm(h, 0.2)
        fired = 0
        for _ in range(180):           # ~3 s
            w.update()
            fired += w.SYS_GetAlarmEvent()
            if fired:
                break
        ok("SYS_SetAlarm ausgeloest", fired)
        ok("SYS_RemoveAlarm", w.SYS_RemoveAlarm(h))
    except Exception as e:
        fail("SYS_Alarm", e)

    # periodischer Alarm: kurz laufen lassen, dann abbrechen + entfernen
    try:
        h2 = w.SYS_CreateAlarm()
        w.SYS_GetAlarmEvent()
        w.SYS_SetPeriodicAlarm(h2, 0.1, 0.1)
        pfired = 0
        for _ in range(120):        # ~2 s
            w.update()
            pfired += w.SYS_GetAlarmEvent()
            if pfired >= 2:
                break
        ok("SYS_SetPeriodicAlarm", pfired)
        ok("SYS_CancelAlarm", w.SYS_CancelAlarm(h2))
        ok("SYS_RemoveAlarm(2)", w.SYS_RemoveAlarm(h2))
    except Exception as e:
        fail("SYS_PeriodicAlarm", e)

    try:
        w.SYS_STDIO_Report(False)
        ok("SYS_STDIO_Report(False)")
    except Exception as e:
        fail("SYS_STDIO_Report", e)


def test_audio():
    section("AUDIO (DMA/DSP - kein Ton, nur Smoke-Test)")
    # StartDMA/InitDMA werden bewusst NICHT ausgefuehrt:
    # das wuerde den Speicherinhalt als Rauschen ausgeben.
    try:
        w.AUDIO_Init()
        ok("AUDIO_Init")
    except Exception as e:
        fail("AUDIO_Init", e)
        return
    for name, fn in [
        ("AUDIO_GetDSPSampleRate", w.AUDIO_GetDSPSampleRate),
        ("AUDIO_GetDMAEnableFlag", w.AUDIO_GetDMAEnableFlag),
        ("AUDIO_GetDMABytesLeft",  w.AUDIO_GetDMABytesLeft),
        ("AUDIO_GetDMALength",     w.AUDIO_GetDMALength),
        ("AUDIO_GetDMAStartAddr",  w.AUDIO_GetDMAStartAddr),
    ]:
        try:
            ok(name, fn())
        except Exception as e:
            fail(name, e)
    try:
        w.AUDIO_SetDSPSampleRate(w.AUDIO_GetDSPSampleRate())  # identity
        ok("AUDIO_SetDSPSampleRate (identity)")
    except Exception as e:
        fail("AUDIO_SetDSPSampleRate", e)
    try:
        w.AUDIO_RegisterDMACallback(True)
        w.AUDIO_GetDMAEvent()
        ok("AUDIO_RegisterDMACallback(True)")
        w.AUDIO_RegisterDMACallback(False)
        ok("AUDIO_GetDMAEvent", w.AUDIO_GetDMAEvent())
    except Exception as e:
        fail("AUDIO DMA-Callback", e)
    # StopDMA/StartDMA (leerer/gestoppter DMA -> kein Ton). InitDMA-Guard pruefen.
    try:
        w.AUDIO_StopDMA()
        w.AUDIO_StartDMA()
        w.AUDIO_StopDMA()
        ok("AUDIO_Start/StopDMA")
    except Exception as e:
        fail("AUDIO_Start/StopDMA", e)
    try:
        # ungueltige Adresse -> muss ValueError werfen (Guard), kein DSI
        raised = False
        try:
            w.AUDIO_InitDMA(0, 32)
        except ValueError:
            raised = True
        ok("AUDIO_InitDMA lehnt ungueltige Adresse ab", raised)
    except Exception as e:
        fail("AUDIO_InitDMA-Guard", e)


def test_audio_play():
    section("AUDIO abspielen (Sinuston ueber DMA)")
    print("Achtung: gibt echten Ton aus (Lautstaerke pruefen)")
    # kurze Tonleiter A4 - E5 - A5
    for freq in (440, 659, 880):
        try:
            print("  Ton " + str(freq) + " Hz ...")
            w.audio_play_tone(freq, 300, 8000)   # blockierend ~0,3 s
            ok("audio_play_tone(" + str(freq) + " Hz)")
        except Exception as e:
            fail("audio_play_tone(" + str(freq) + ")", e)
            break
    # kurzer leiserer Doppel-Piep
    try:
        w.audio_play_tone(1000, 120, 4000)
        w.audio_play_tone(1500, 120, 4000)
        ok("Doppel-Piep")
    except Exception as e:
        fail("audio_play_tone piep", e)


def test_graphics():
    section("Grafik: surface / draw / png_show / render_text (CPU)")
    WHITE = (255, 255, 255, 255)
    RED   = (255, 0, 0, 255)
    GRN   = (0, 255, 0, 255)
    BLU   = (0, 0, 64, 255)

    # --- Surface-API (CPU-RGBA-Puffer) ---
    try:
        w.surface_new("t_surf", 64, 48)
        ok("surface_new")
        ok("surface_get_size", w.surface_get_size("t_surf"))
        w.surface_fill("t_surf", BLU);        ok("surface_fill")
        w.surface_set_target("t_surf");       ok("surface_set_target")
        w.draw_rect(2, 2, 20, 10, RED, 0.0);  ok("draw_rect")
        w.draw_circle(40, 24, 8, GRN);        ok("draw_circle")
        w.draw_oval(10, 30, 30, 12, WHITE, 0.0); ok("draw_oval")
        try:
            w.render_text(2, 2, "hi", 1, 0, WHITE, 0.0); ok("render_text")
        except Exception as e:
            fail("render_text", e)
        w.surface_clear_target();             ok("surface_clear_target")
        w.surface_blit("t_surf", None, 20, 20); ok("surface_blit")
        w.blit("t_surf", 110, 20);            ok("blit")
    except Exception as e:
        fail("surface/draw", e)

    # --- PNG auf den Bildschirm (CPU-Blit) ---
    try:
        w.png_load_embedded()
        w.png_show(0, 0);                              ok("png_show")
        w.png_show_scaled(0, 0, 100, 60);              ok("png_show_scaled")
        w.png_show_region(0, 0, 32, 32, 10, 10);       ok("png_show_region")
        w.png_show_region_scaled(0, 0, 32, 32, 10, 10, 64, 64); ok("png_show_region_scaled")
        w.png(0, 0, 0, 0, 32, 32, 64, 64);             ok("png (png_draw)")
        w.png_show_fullscreen();                       ok("png_show_fullscreen")
    except Exception as e:
        fail("png_show*", e)
    try:
        w.png_load_embedded_named("test_png"); ok("png_load_embedded_named")
    except Exception as e:
        fail("png_load_embedded_named (optional)", e)
    # png_quad ist GX-Pfad: ohne rendering_init sauber abgelehnt (kein DSI)
    try:
        w.png_quad(0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0, 0, 0, 64, 64)
        ok("png_quad")
    except RuntimeError:
        ok("png_quad (ohne GX korrekt abgelehnt)")
    except Exception as e:
        fail("png_quad", e)

    # --- set_screen_size (mit Reset) + render_update ---
    try:
        w.set_screen_size(640, 480)
        w.set_screen_size(0, 0)              # zuruecksetzen auf physisch
        ok("set_screen_size (+reset)")
    except Exception as e:
        fail("set_screen_size", e)
    try:
        w.render_update(); ok("render_update")
    except Exception as e:
        fail("render_update", e)


def test_con():
    section("CON (Textkonsole)")
    try:
        cols, rows = w.CON_GetMetrics()
        ok("CON_GetMetrics", str(cols) + "x" + str(rows))
    except Exception as e:
        fail("CON_GetMetrics", e)
    try:
        col, row = w.CON_GetPosition()
        ok("CON_GetPosition", "(" + str(col) + "," + str(row) + ")")
    except Exception as e:
        fail("CON_GetPosition", e)
    # CON_EnableGecko NICHT aufrufen: wuerde die Ausgabe auf USB-Gecko umleiten
    # (Bildschirm bliebe leer). Nur Vorhandensein pruefen.
    ok("CON_EnableGecko vorhanden", hasattr(w, "CON_EnableGecko"))


def test_pad_sampling():
    section("PAD Sampling-Callback")
    try:
        w.PAD_Init()
    except Exception:
        pass
    try:
        w.PAD_SetSamplingCallback(True)
        w.PAD_GetSamplingEvent()       # Zaehler leeren
        n = 0
        for _ in range(60):            # ~1 s
            w.update()
            n += w.PAD_GetSamplingEvent()
        w.PAD_SetSamplingCallback(False)
        ok("PAD_SetSamplingCallback/GetSamplingEvent", n)
    except Exception as e:
        fail("PAD_Sampling", e)


def test_netapi():
    section("Netzwerk-API (Sockets, MAC, inet_*)")
    # --- reine Umwandlungen, kein Netz noetig ---
    try:
        a = w.inet_addr("192.168.1.10")
        ok("inet_addr", a)
        b = w.inet_aton("192.168.1.10")
        ok("inet_aton", b)
        ok("inet_ntoa", w.inet_ntoa(b if b is not None else a))
    except Exception as e:
        fail("inet_*", e)

    if not w.IsNetReady():
        print("(Netz nicht bereit - Socket-Teil uebersprungen)")
        return

    try:
        ok("net_get_status",      w.net_get_status())
        ok("net_gethostip",       repr(w.net_gethostip()))
        ok("net_get_mac_address", w.net_get_mac_address())
    except Exception as e:
        fail("net_get*", e)

    # --- Socket erstellen / binden / lauschen / schliessen ---
    s = -1
    try:
        s = w.net_socket(w.AF_INET, w.SOCK_STREAM, 0)
        ok("net_socket", s)
        if s >= 0:
            ok("net_setsockopt SO_REUSEADDR",
               w.net_setsockopt(s, w.SOL_SOCKET, w.SO_REUSEADDR, 1))
            ok("net_bind :8099",    w.net_bind(s, "", 8099))
            ok("net_listen",        w.net_listen(s, 1))
            ok("net_getsockname",   w.net_getsockname(s))
            ok("net_fcntl(F_GETFL)", w.net_fcntl(s, 3, 0))
            ok("net_poll",          w.net_poll([(s, w.POLLIN)], 0))
    except Exception as e:
        fail("net socket", e)
    finally:
        if s >= 0:
            try:
                ok("net_close", w.net_close(s))
            except Exception as e:
                fail("net_close", e)

    # --- Non-Blocking-Socket: sonst blockierende Ops sicher testen ---
    # FIONBIO=1 macht accept/connect/recv/read/recvfrom sofort zurueckkehren.
    s2 = -1
    try:
        s2 = w.net_socket(w.AF_INET, w.SOCK_STREAM, 0)
        if s2 >= 0:
            ok("net_ioctl FIONBIO", w.net_ioctl(s2, w.FIONBIO, 1))
            ok("net_bind :8098",   w.net_bind(s2, "", 8098))
            ok("net_listen",       w.net_listen(s2, 1))
            ok("net_accept (nb)",  w.net_accept(s2)[0])            # sofort < 0
            ok("net_connect (nb)", w.net_connect(s2, "127.0.0.1", 9))
            ok("net_send",         w.net_send(s2, b"x"))
            ok("net_write",        w.net_write(s2, b"y"))
            ok("net_recv (nb)",    w.net_recv(s2, 8))
            ok("net_read (nb)",    w.net_read(s2, 8))
            ok("net_shutdown",     w.net_shutdown(s2, 2))
    except Exception as e:
        fail("net non-blocking", e)
    finally:
        if s2 >= 0:
            w.net_close(s2)

    # UDP: sendto / recvfrom (non-blocking)
    s3 = -1
    try:
        s3 = w.net_socket(w.AF_INET, w.SOCK_DGRAM, 0)
        if s3 >= 0:
            w.net_ioctl(s3, w.FIONBIO, 1)
            ok("net_sendto",       w.net_sendto(s3, b"z", "127.0.0.1", 9))
            ok("net_recvfrom (nb)", w.net_recvfrom(s3, 8))
    except Exception as e:
        fail("net udp", e)
    finally:
        if s3 >= 0:
            w.net_close(s3)

    # --- DNS (kann offline fehlschlagen) ---
    try:
        ok("net_gethostbyname", repr(w.net_gethostbyname("example.com")))
    except Exception as e:
        fail("net_gethostbyname", e)


def test_png():
    section("PNG (load / info / save / unload)")

    #w.usleep(1000000)
    loaded = False
    try:
        wh = w.png_load_embedded()
        ok("png_load_embedded", wh)
        loaded = True
    except Exception as e:
        fail("png_load_embedded (evtl. nicht gelinkt)", e)

    print("press A to continue...")
    while True:
        w.update()
        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0):
            break

    print("22222222222222222222222222222")
    #w.usleep(1000000)
    if not loaded:
        print("not loaded")
        #w.usleep(1000000)
        for p in ["usb:/data/test.png", "usb1:/data/test.png"]:
            print(p)
            #w.usleep(1000000)
            try:
                wh = w.png_load(p)
                ok("png_load (" + p + ")", wh)
                loaded = True
                break
            except Exception as e:
                fail("png_load (" + p + ")", e)

    if not loaded:
        print("  -> kein PNG verfuegbar, PNG-Tests uebersprungen")
        #w.usleep(1000000)
        return

    #w.usleep(1000000)
    try:
        ok("png_info", w.png_info())
    except Exception as e:
        fail("png_info", e)

    #w.usleep(1000000)
    try: 
        ok("text_length('test',2)", w.text_length("test", 2))
    except Exception as e:
        fail("text_length", e)

    
    try:
        w.png_save("usb:/wiitools_png_selftest.png")
        ok("png_save")
        # Readback-Check: Datei wieder einlesen und PNG-Header pruefen
        data = w.read_file("usb:/wiitools_png_selftest.png")
        if data and len(data) > 8 and data[:4] == b"\x89PNG":
            ok("png_save readback", str(len(data)) + "B, PNG-Header ok")
        else:
            fail("png_save readback", "Datei leer/kein PNG")
        w.remove("usb:/wiitools_png_selftest.png")
    except Exception as e:
        fail("png_save", e)

    try:
        w.png_load_named("usb:/data/test.png", "named_test")
        ok("png_load_named")
    except Exception as e:
        fail("png_load_named (SD)", e)

    #w.usleep(1000000)
    try:
        w.png_use("__default__")
        ok("png_use('__default__')")
    except Exception as e:
        fail("png_use", e)

    #w.usleep(1000000)
    try:
        info = w.png_info()
        ok("png_info nach png_use", info)
    except Exception as e:
        fail("png_info nach png_use", e)

    #w.usleep(1000000)
    try:
        w.png_unload()
        ok("png_unload")
    except Exception as e:
        fail("png_unload", e)

    #w.usleep(1000000)
    try:
        w.png_unload_all()
        ok("png_unload_all")
    except Exception as e:
        fail("png_unload_all", e)


def test_network():
    section("Netzwerk (IsNetReady / get_local_ip)")
    print("(Warte auf Netzwerk... A druecken zum Ueberspringen)")
    try:
        # Schritt 1: warten bis net_init() fertig ist
        while not w.IsNetReady():
            if w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0):
                fail("IsNetReady", "vom Benutzer uebersprungen")
                return
            w.update()
        ok("IsNetReady", 1)

        # Schritt 2: warten bis IP wirklich zugewiesen ist (wie net_gethostip() in C)
        ip = ""
        for _ in range(50):   # max 5 Sek (50 x 100ms)
            ip = w.get_local_ip()
            if ip and ip != "0.0.0.0":
                break
            w.usleep(100000)
        ok("get_local_ip", repr(ip))
    except Exception as e:
        fail("get_local_ip", e)
        return


def test_curl():
    section("curl_get / curl_post / curl_request")
    if not w.IsNetReady():
        fail("curl (Netz nicht bereit)", "IsNetReady()==0")
        return
    print("(kann 10-30 Sek. dauern...)")

    try:
        r = w.curl_get(
            "https://example.com",
            timeout_ms=15000,
            verify_peer=0,
            verify_host=0,
        )
        ok("curl_get ok",     r.get("ok"))
        ok("curl_get status", r.get("status"))
        ok("curl_get body",   str(len(r.get("body", b""))) + "B")
        if r.get("error"):
            print("      error: " + str(r.get("error")))
    except Exception as e:
        fail("curl_get", e)

    try:
        r = w.curl_post(
            "https://example.com",
            b"hello=world",
            timeout_ms=15000,
            verify_peer=0,
            verify_host=0,
        )
        ok("curl_post ok",     r.get("ok"))
        ok("curl_post status", r.get("status"))
        ok("curl_post body",   str(len(r.get("body", b""))) + "B")
    except Exception as e:
        fail("curl_post", e)
        
    try:
        r = w.curl_request(
            "HEAD",
            "https://example.com",
            timeout_ms=10000,
            verify_peer=0,
            verify_host=0,
        )
        ok("curl_request HEAD ok",     r.get("ok"))
        ok("curl_request HEAD status", r.get("status"))
    except Exception as e:
        fail("curl_request HEAD", e)


_HTTP_BASE = "http://192.168.15.152:8000"

def test_curl_http():
    section("curl HTTP lokal (" + _HTTP_BASE + ")")
    if not w.IsNetReady():
        fail("curl_http (Netz nicht bereit)", "IsNetReady()==0")
        return

    try:
        r = w.curl_get(
            _HTTP_BASE + "/",
            timeout_ms=10000,
            verify_peer=0,
            verify_host=0,
        )
        ok("curl_get ok",     r.get("ok"))
        ok("curl_get status", r.get("status"))
        ok("curl_get body",   str(len(r.get("body", b""))) + "B")
        if r.get("error"):
            print("      error: " + str(r.get("error")))
    except Exception as e:
        fail("curl_get", e)

    try:
        r = w.curl_post(
            _HTTP_BASE + "/",
            b"hello=world",
            timeout_ms=10000,
            verify_peer=0,
            verify_host=0,
        )
        ok("curl_post ok",     r.get("ok"))
        ok("curl_post status", r.get("status"))
        ok("curl_post body",   str(len(r.get("body", b""))) + "B")
        if r.get("error"):
            print("      error: " + str(r.get("error")))
    except Exception as e:
        fail("curl_post", e)

    try:
        r = w.curl_request(
            "HEAD",
            _HTTP_BASE + "/",
            timeout_ms=10000,
            verify_peer=0,
            verify_host=0,
        )
        ok("curl_request HEAD ok",     r.get("ok"))
        ok("curl_request HEAD status", r.get("status"))
        if r.get("error"):
            print("      error: " + str(r.get("error")))
    except Exception as e:
        fail("curl_request HEAD", e)


# ----------------------------------------------------- Schreibtest (SD / USB) --

def _test_write(device):
    """Schreibt eine Datei auf <device>:/, liest sie zurueck und loescht sie."""
    section("Schreibtest auf " + device + ":/")
    path = device + ":/wiitools_write_test.txt"
    payload = b"wiitools write test 0123456789\n"
    try:
        n = w.write_file(path, payload)
        ok("write_file", str(n) + "B")
    except Exception as e:
        fail("write_file (" + device + ")", e)
        return
    try:
        got = w.read_file(path)
        if got == payload:
            ok("read_file (Inhalt korrekt)", str(len(got)) + "B")
        else:
            fail("read_file Inhalt falsch", repr(got[:32]))
    except Exception as e:
        fail("read_file (" + device + ")", e)
    try:
        w.remove(path)
        ok("remove")
    except Exception as e:
        fail("remove (" + device + ")", e)


def test_write_sd():
    _test_write("sd")


def test_write_usb():
    _test_write("usb")

import threading
import time

THREADS = 4
WORK_TIME = 2.0

barrier = threading.Barrier(THREADS)

start_times = [0] * THREADS
end_times = [0] * THREADS


def worker2(i):
    print(f"Thread {i} bereit")

    # Alle Threads warten hier.
    barrier.wait()

    start_times[i] = time.perf_counter()
    print(f"Thread {i} gestartet")

    # "Arbeit"
    time.sleep(WORK_TIME)

    end_times[i] = time.perf_counter()
    print(f"Thread {i} beendet")


def test_threading2():
    threads = []

    t0 = time.perf_counter()

    for i in range(THREADS):
        t = threading.Thread(target=worker2, args=(i,))
        threads.append(t)
        t.start()

    for t in threads:
        t.join()

    total = time.perf_counter() - t0

    print()
    print(f"Gesamtzeit: {total:.3f} s")

    for i in range(THREADS):
        print(
            f"Thread {i}: "
            f"Start={start_times[i]-t0:.3f}s  "
            f"Ende={end_times[i]-t0:.3f}s"
        )

    if total < WORK_TIME * 1.5:
        print("\n✓ Threads liefen parallel.")
    else:
        print("\n✗ Threads liefen vermutlich nacheinander.")
    wait_a()


def test_threading():
    print("test 1")
    test_threading2()
    section("threading")
    phase = "import"

    try:
        import _thread
        import threading
        ok("import threading", threading.__name__)
        ok("import _thread", _thread.__name__)
    except Exception as e:
        fail("threading import", e)
        return

    try:
        main_ident = threading.get_ident()
        ok("main thread ident", main_ident)
    except Exception as e:
        fail("threading.get_ident", e)
        return

    try:
        rlock = threading.RLock()
        ok("RLock implementation", rlock.__class__.__name__ + " aus " + rlock.__class__.__module__)
    except Exception as e:
        fail("threading.RLock", e)
        return

    ready = threading.Event()
    done = threading.Event()
    gate = threading.Lock()
    local = threading.local()
    errors = []
    results = []
    workers_done = [0]
    worker_count = 3
    phase = "thread setup"

    def worker(idx):
        try:
            local.worker_idx = idx
            ident_before = threading.get_ident()
            ready.wait(2.0)
            ident_after_wait = threading.get_ident()

            subtotal = 0
            for value in range(2000):
                subtotal += idx + value

            with gate:
                if getattr(local, "worker_idx", None) != idx:
                    errors.append("TLS mismatch in worker " + str(idx))
                ident_final = threading.get_ident()
                if ident_before != ident_after_wait or ident_before != ident_final:
                    errors.append(
                        "worker " + str(idx) + " ident instabil: "
                        + str((ident_before, ident_after_wait, ident_final))
                    )
                results.append((idx, ident_final, subtotal))
                workers_done[0] += 1
                if workers_done[0] == worker_count:
                    done.set()
        except Exception as e:
            with gate:
                errors.append("worker " + str(idx) + ": " + repr(e))
                done.set()
    print("[DBG] threading: vor thread start")
    #wait_a()
    print("[DBG] threading: nach wait, starte threads")

    threads = []
    try:
        for idx in range(worker_count):
            print("[DBG] threading: baue thread " + str(idx))
            t = threading.Thread(target=worker, args=(idx,), name="wii-worker-" + str(idx))
            threads.append(t)
            print("[DBG] threading: start thread " + str(idx))
            t.start()
            print("[DBG] threading: thread " + str(idx) + " gestartet")
        ok("threads started", len(threads))
    except Exception as e:
        fail("thread start", e, "Phase=" + phase + " gestartet=" + str(len(threads)))
        return
    
    print("[DBG] threading: alle start() fertig")
    #wait_a()
    print("[DBG] threading: setze ready event")

    phase = "worker run"
    ready.set()
    if not done.wait(5.0):
        fail("thread completion",
             "timeout waiting for workers",
             "Phase=" + phase + " fertig=" + str(workers_done[0]) + "/" + str(worker_count))
    else:
        ok("thread completion", workers_done[0])
    
    print("[DBG] threading: wait(done) vorbei")
    #wait_a()
    print("[DBG] threading: beginne join")

    phase = "join"
    for t in threads:
        t.join(1.0)
    #wait_a()

    alive = [t.name for t in threads if t.is_alive()]
    if alive:
        fail("thread join", ", ".join(alive), "Noch aktiv: " + ", ".join(alive))
    else:
        ok("thread join")

    #wait_a()

    if errors:
        fail("thread worker errors",
             "; ".join(errors),
             "Phase=" + phase + " Ergebnisse=" + str(len(results)) + "/" + str(worker_count))
        return
    
    #wait_a()

    phase = "verification"
    try:
        idents = [ident for _, ident, _ in results]
        if len(results) != worker_count:
            fail("thread results",
                 "nur " + str(len(results)) + "/" + str(worker_count),
                 "Worker fertig=" + str(workers_done[0]) + " Resultate=" + str(results))
        elif any(ident == main_ident for ident in idents):
            fail("thread idents",
                 "worker ident == main ident",
                 "main=" + str(main_ident) + " worker=" + str(idents))
        elif len(set(idents)) != worker_count:
            fail("thread idents", "nicht eindeutig", "worker=" + str(idents))
        else:
            ok("thread idents", str(idents))
        #wait_a()

        expected = [sum(idx + value for value in range(2000)) for idx in range(worker_count)]
        got = sorted(subtotal for _, _, subtotal in results)
        if got != sorted(expected):
            fail("thread workload",
                 "unerwartete Summen",
                 "erwartet=" + str(sorted(expected)) + " bekommen=" + str(got))
        else:
            ok("thread workload", str(got))
        #wait_a()
    except Exception as e:
        fail("thread verification", e, "Phase=" + phase + " results=" + str(results))


# --------------------------------------------------------- Ergebnis-Zusammenfassung --

def test_interpreters():
    """Sub-interpreter smoke test (_interpreters .so + concurrent.interpreters).

    Every step prints BEFORE it runs, so if the console freezes / the Wii
    crashes the last printed line shows which step is the culprit.
    """
    section("interpreters")
    import traceback

    # 1) Import the three extension modules (loaded from {dev}:/python/lib/*.so)
    mods = {}
    for name in ("_interpreters", "_interpqueues", "_interpchannels"):
        print("  import " + name + " ...")
        try:
            mods[name] = __import__(name)
            ok("import " + name, getattr(mods[name], "__file__", "built-in"))
        except Exception as e:
            fail("import " + name, e)
            print(traceback.format_exc())
    interp = mods.get("_interpreters")
    if interp is None:
        return

    # 2) Main interpreter id / list
    try:
        print("  get_current / list_all ...")
        cur = interp.get_current()
        ok("get_current", str(cur))
        ok("list_all", str(interp.list_all()))
    except Exception as e:
        fail("get_current/list_all", e)
        print(traceback.format_exc())

    # 3) Create a sub-interpreter. Default config is 'isolated' (needs
    #    multi-interp-safe extensions); fall back to the 'legacy' config.
    iid = None
    try:
        print("  create() [isolated] ...")
        iid = interp.create()
        ok("create isolated", str(iid))
    except Exception as e:
        fail("create isolated", e)
        try:
            print("  create(legacy) ...")
            iid = interp.create(interp.new_config("legacy"))
            ok("create legacy", str(iid))
        except Exception as e2:
            fail("create legacy", e2)
            print(traceback.format_exc())
    if iid is None:
        return

    # 4) Run code inside it (exec returns None on success, else error info)
    try:
        print("  exec: 1+1 ...")
        res = interp.exec(iid, "x = 1 + 1")
        if res is None:
            ok("exec simple")
        else:
            fail("exec simple", str(res))
        print("  exec: import sys ...")
        res = interp.exec(iid, "import sys\nassert 'wiitools' not in sys.modules or True")
        if res is None:
            ok("exec import sys")
        else:
            fail("exec import sys", str(res))
        print("  exec: print ...")
        res = interp.exec(iid, "print('hello from subinterpreter')")
        if res is None:
            ok("exec print")
        else:
            fail("exec print", str(res))
    except Exception as e:
        fail("exec", e)
        print(traceback.format_exc())

    # 5) Isolation: a global set in the sub-interpreter must not leak here
    try:
        print("  isolation check ...")
        interp.exec(iid, "import builtins; builtins.__wii_iso_marker = 1")
        import builtins
        if hasattr(builtins, "__wii_iso_marker"):
            fail("isolation", "builtins leaked into main interpreter")
        else:
            ok("isolation", "builtins separate")
    except Exception as e:
        fail("isolation", e)

    # 6) Run in a Python thread (what a subprocess shim would do)
    try:
        print("  exec inside threading.Thread ...")
        import threading
        out = []
        def _run():
            try:
                out.append(interp.exec(iid, "y = 40 + 2"))
            except Exception as ex:
                out.append(ex)
        t = threading.Thread(target=_run)
        t.start()
        t.join()
        if out and out[0] is None:
            ok("exec in thread")
        else:
            fail("exec in thread", str(out))
    except Exception as e:
        fail("exec in thread", e)
        print(traceback.format_exc())

    # 7) Destroy
    try:
        print("  destroy ...")
        interp.destroy(iid)
        ok("destroy", str(interp.list_all()))
    except Exception as e:
        fail("destroy", e)
        print(traceback.format_exc())

    # 8) High-level API (PEP 734)
    try:
        print("  import concurrent.interpreters ...")
        import concurrent.interpreters as ci
        ok("import concurrent.interpreters")
        print("  ci.create() + ci.exec ...")
        i2 = ci.create()
        i2.exec("z = 3")
        i2.close()
        ok("concurrent.interpreters create/exec/close")
    except Exception as e:
        fail("concurrent.interpreters", e)
        print(traceback.format_exc())


def test_subprocess():
    """os.system / subprocess on the Wii (in-process emulation, see _wii_proc).

    Each step prints BEFORE it runs so a hang/crash shows the culprit."""
    section("subprocess")
    import traceback

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()          # commit the log to the card BEFORE the risky step
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    import os, subprocess
    step("import _wii_proc", lambda: __import__("_wii_proc").__file__)

    def t_system():
        rc = os.system("echo from-os-system")
        assert rc == 0, rc
        return "rc=0"
    step("os.system echo", t_system)

    def t_run_builtin():
        r = subprocess.run(["echo", "hello"], capture_output=True, text=True)
        assert r.returncode == 0 and r.stdout == "hello\n", r
        return repr(r.stdout)
    step("subprocess.run echo", t_run_builtin)

    def t_shell_pipe():
        out = subprocess.check_output("echo abc | grep b", shell=True, text=True)
        assert out == "abc\n", out
        return repr(out)
    step("shell pipe", t_shell_pipe)

    def t_exit_code():
        assert subprocess.run("exit 5", shell=True).returncode == 5
        try:
            subprocess.check_call(["false"])
        except subprocess.CalledProcessError as e:
            return "CalledProcessError rc=" + str(e.returncode)
        raise AssertionError("no CalledProcessError")
    step("exit codes", t_exit_code)

    def t_notfound():
        try:
            subprocess.run(["no_such_cmd_xyz"])
        except FileNotFoundError:
            return "FileNotFoundError"
        raise AssertionError("expected FileNotFoundError")
    step("command not found", t_notfound)

    def t_files():
        d = sys.prefix + "/tmp"
        os.makedirs(d, exist_ok=True)
        f = d + "/_proc_test.txt"
        subprocess.run("echo line1 > " + f + "; echo line2 >> " + f, shell=True, check=True)
        out = subprocess.check_output(["cat", f], text=True)
        subprocess.run(["rm", f], check=True)
        assert out == "line1\nline2\n", out
        return "redirect+cat+rm"
    step("redirects / files", t_files)

    def t_elf_hello():
        # native PPC-ELF program from {dev}:/python/bin (wiibin/hello.c):
        # stdout/stderr are redirected like stdout=PIPE, exit(3) ends only its thread
        r = subprocess.run(["hello", "a", "b"], capture_output=True, text=True)
        assert r.returncode == 3, (r.returncode, r.stdout, r.stderr)
        assert "argc=3" in r.stdout and "argv[1]=a" in r.stdout, r.stdout
        assert "goes to stderr" in r.stderr, r.stderr
        return "rc=3 argc=3 stderr ok"
    step("ELF program hello (bin/)", t_elf_hello)

    def t_elf_upper():
        r = subprocess.run(["upper"], input="elf stdin\n", capture_output=True, text=True)
        assert r.returncode == 0 and r.stdout == "ELF STDIN\n", (r.returncode, r.stdout)
        return repr(r.stdout)
    step("ELF program upper (stdin)", t_elf_upper)

    def t_elf_pipe():
        out = subprocess.check_output("echo shell | upper", shell=True, text=True)
        assert out == "SHELL\n", out
        return repr(out)
    step("shell pipe into ELF program", t_elf_pipe)

    def t_elf_assert():
        # a failing child must NOT take the whole system down (no jump to the
        # system menu): only that program ends, with 134 and the message on stderr
        r = subprocess.run(["fail", "assert"], capture_output=True, text=True)
        assert r.returncode == 134, (r.returncode, r.stdout, r.stderr)
        assert "assertion" in r.stderr and "deliberate" in r.stderr, r.stderr
        return "rc=134, system still alive"
    step("child assert() does not kill the system", t_elf_assert)

    def t_elf_abort():
        r = subprocess.run(["fail", "abort"], capture_output=True, text=True)
        assert r.returncode == 134 and "abort() called" in r.stderr, (r.returncode, r.stderr)
        return "rc=134, system still alive"
    step("child abort() does not kill the system", t_elf_abort)

    def t_elf_exit7():
        assert subprocess.run(["fail", "exit"]).returncode == 7
        return "rc=7"
    step("child exit(7)", t_elf_exit7)

    def t_python_child():
        r = subprocess.run([sys.executable, "-c",
                            "import sys; print('child', sys.argv[1:]); sys.exit(3)", "a", "b"],
                           capture_output=True, text=True)
        assert r.returncode == 3 and "child ['a', 'b']" in r.stdout, (r.returncode, r.stdout, r.stderr)
        return r.stdout.strip()
    step("python child (sub-interpreter)", t_python_child)

    def t_python_stdin():
        r = subprocess.run(["python", "-c", "import sys; print(sys.stdin.read().upper(), end='')"],
                           input="wii\n", capture_output=True, text=True)
        assert r.stdout == "WII\n", r
        return repr(r.stdout)
    step("python child stdin", t_python_stdin)

    def t_python_err():
        r = subprocess.run(["python", "-c", "raise ValueError('boom')"],
                           capture_output=True, text=True)
        assert r.returncode == 1 and "ValueError: boom" in r.stderr, r
        return "traceback captured"
    step("python child exception", t_python_err)

    def t_child_runpy():
        # Does runpy import inside a sub-interpreter?  (shows the REAL error if not)
        # (runpy is a FROZEN module: it has no __file__, so print its name)
        r = subprocess.run([sys.executable, "-c",
                            "import runpy; print('runpy ok:', runpy.__name__, "
                            "getattr(runpy, '__file__', '<frozen>'))"],
                           capture_output=True, text=True)
        if r.returncode != 0:
            print("child stderr:\n" + r.stderr)
        assert r.returncode == 0, "import runpy failed in the child: " + r.stderr[-400:]
        return r.stdout.strip()
    step("python child: import runpy", t_child_runpy)

    def t_child_runpy_file():
        # same thing runpy.run_path does for a script path on sd:/
        path = sys.prefix + "/main2.py"
        if not os.path.exists(path):
            return "skipped (no " + path + ")"
        r = subprocess.run([sys.executable, "-c",
                            "import runpy,sys; runpy.run_path(%r, run_name='__main__')" % path],
                           capture_output=True, text=True)
        print("runpy.run_path -> rc=%d\n%s%s" % (r.returncode, r.stdout, r.stderr[-600:]))
        # needs the Wii startup patches inside the child (sys._wii_patch_src):
        # without them os.path.abspath('sd:/x') gives 'sd:/sd:/x' -> OSError
        assert r.returncode == 0 and "hello from main2.py" in r.stdout, \
            "rc=%d stderr=%r" % (r.returncode, r.stderr[-300:])
        return "rc=0 (Wii path patches active in the child)"
    step("python child: runpy.run_path(main2.py)", t_child_runpy_file)

    def t_child_module():
        # "python -m mod" goes through runpy.run_module in the child
        r = subprocess.run([sys.executable, "-m", "json.tool"], input='{"a": 1}',
                           capture_output=True, text=True)
        if r.returncode != 0:
            print("child stderr:\n" + r.stderr)
        assert r.returncode == 0 and '"a": 1' in r.stdout, (r.returncode, r.stdout, r.stderr[-300:])
        return "rc=0, " + repr(r.stdout)
    step("python child: python -m json.tool", t_child_module)

    def t_main2():
        path = sys.prefix + "/main2.py"
        if not os.path.exists(path):
            return "skipped (no " + path + ")"
        r = subprocess.run(["python", path], capture_output=True, text=True)
        print(r.stdout)
        if r.stderr:
            print("child stderr:\n" + r.stderr)     # the traceback, if any
        assert r.returncode == 0, "rc=%d stderr=%r" % (r.returncode, r.stderr[-300:])
        return "rc=0, stdout=" + repr(r.stdout)
    step("python main2.py", t_main2)


def test_kill():
    """Popen.kill()/terminate() must really stop children (rc == -9).

    Kept out of test_subprocess: the 'busy' cases need the forced stop, which
    parks the child's thread (its memory is leaked)."""
    section("kill")
    import traceback, time, subprocess

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    def killed_rc(cmd, **kw):
        """start, let it run ~0.3 s, kill, return (returncode, seconds to die)."""
        p = subprocess.Popen(cmd, **kw)
        time.sleep(0.3)
        assert p.poll() is None, "child ended on its own (rc=%s)" % p.returncode
        t0 = time.monotonic()
        p.kill()
        rc = p.wait(timeout=15)
        return rc, time.monotonic() - t0

    def t_sleep():
        rc, dt = killed_rc("sleep 30", shell=True)
        assert rc == -9 and dt < 3, (rc, dt)
        return "rc=-9 after %.2fs" % dt
    step("kill: shell 'sleep 30'", t_sleep)

    def t_chain():
        rc, dt = killed_rc("sleep 30; echo never", shell=True, stdout=subprocess.PIPE)
        assert rc == -9 and dt < 3, (rc, dt)
        return "rc=-9 after %.2fs, 'echo never' did not run" % dt
    step("kill: shell list stops", t_chain)

    def t_elf_print():
        rc, dt = killed_rc(["spin", "print"], stdout=subprocess.DEVNULL)
        assert rc == -9 and dt < 5, (rc, dt)
        return "rc=-9 after %.2fs" % dt
    step("kill: ELF endless output", t_elf_print)

    def t_elf_read():
        rc, dt = killed_rc(["spin", "read"], stdin=subprocess.PIPE,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        assert rc == -9 and dt < 5, (rc, dt)
        return "rc=-9 after %.2fs (was blocked in read)" % dt
    step("kill: ELF blocked in stdin read", t_elf_read)

    def t_elf_busy():
        rc, dt = killed_rc(["spin", "busy"], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL)
        assert rc == -9 and dt < 8, (rc, dt)
        return "rc=-9 after %.2fs (forced: thread parked)" % dt
    step("kill: ELF compute loop (forced)", t_elf_busy)

    def t_py_print():
        rc, dt = killed_rc([sys.executable, "-c", "while True: print('x')"],
                           stdout=subprocess.DEVNULL)
        assert rc == -9 and dt < 5, (rc, dt)
        return "rc=-9 after %.2fs" % dt
    step("kill: python child endless output", t_py_print)

    def t_py_busy():
        rc, dt = killed_rc([sys.executable, "-c", "while True: pass"],
                           stdout=subprocess.DEVNULL)
        assert rc == -9 and dt < 10, (rc, dt)
        return "rc=-9 after %.2fs (forced: thread parked)" % dt
    step("kill: python child compute loop (forced)", t_py_busy)

    def t_after():
        # the system must still work after force-stopped children
        r = subprocess.run(["echo", "alive"], capture_output=True, text=True)
        assert r.stdout == "alive\n", r
        return "still alive"
    step("system alive after kills", t_after)


def test_os_proc():
    """os.getpid/getppid/kill/waitpid/wait/spawn* on the in-process "processes"."""
    section("os process functions")
    import traceback, time, subprocess

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    import os

    def t_ids():
        assert os.getpid() == 1 and os.getppid() == 0, (os.getpid(), os.getppid())
        return "pid=%d ppid=%d" % (os.getpid(), os.getppid())
    step("getpid / getppid", t_ids)

    def t_child_ids():
        r = subprocess.run(["python", "-c",
                            "import os; print(os.getpid(), os.getppid())"],
                           capture_output=True, text=True)
        cpid, cppid = map(int, r.stdout.split())
        assert cppid == os.getpid() and cpid != os.getpid(), r.stdout
        return "child pid=%d ppid=%d" % (cpid, cppid)
    step("python child sees its own pid", t_child_ids)

    def t_spawn_wait():
        rc = os.spawnl(os.P_WAIT, "sh", "sh", "-c", "exit 3")
        assert rc == 3, rc
        rc = os.spawnv(os.P_WAIT, "echo", ["echo", "spawned"])
        assert rc == 0, rc
        return "rc 3 and 0"
    step("spawnl/spawnv P_WAIT", t_spawn_wait)

    def t_spawn_nowait():
        pid = os.spawnlp(os.P_NOWAIT, "sh", "sh", "-c", "exit 7")
        assert pid > 1, pid
        got, status = os.waitpid(pid, 0)
        assert got == pid and os.WIFEXITED(status) and os.WEXITSTATUS(status) == 7, (got, status)
        try:
            os.waitpid(pid, 0)
        except ChildProcessError:
            return "pid %d, exit 7, then ECHILD" % pid
        raise AssertionError("second waitpid did not raise ChildProcessError")
    step("spawn P_NOWAIT + waitpid", t_spawn_nowait)

    def t_wnohang():
        pid = os.spawnlp(os.P_NOWAIT, "sleep", "sleep", "30")
        assert os.waitpid(pid, os.WNOHANG) == (0, 0)
        os.kill(pid, 9)
        got, status = os.waitpid(pid, 0)
        assert got == pid and os.WIFSIGNALED(status) and os.WTERMSIG(status) == 9, status
        return "WNOHANG -> (0,0), killed -> signal 9"
    step("WNOHANG + os.kill", t_wnohang)

    def t_wait_any():
        a = os.spawnlp(os.P_NOWAIT, "sh", "sh", "-c", "exit 1")
        b = os.spawnlp(os.P_NOWAIT, "sh", "sh", "-c", "exit 2")
        seen = {}
        for _ in range(2):
            pid, st = os.wait()
            seen[pid] = os.WEXITSTATUS(st)
        assert seen == {a: 1, b: 2}, seen
        try:
            os.wait()
        except ChildProcessError:
            return "both reaped, then ECHILD"
        raise AssertionError("wait() without children did not raise")
    step("os.wait()", t_wait_any)

    def t_kill_popen():
        p = subprocess.Popen(["sleep", "30"])
        time.sleep(0.2)
        os.kill(p.pid, 0)                  # exists
        os.kill(p.pid, 15)
        assert p.wait() == -15, p.returncode
        try:
            os.kill(p.pid, 0)
        except ProcessLookupError:
            return "kill(15) -> -15, then ESRCH"
        raise AssertionError("kill of a reaped pid did not raise")
    step("os.kill on a Popen child", t_kill_popen)

    def t_exec():
        r = subprocess.run(["python", "-c",
            "import os\nos.execlp('echo', 'echo', 'via-exec')\nprint('NOT REACHED')"],
            capture_output=True, text=True)
        assert r.returncode == 0 and r.stdout == "via-exec\n", (r.returncode, r.stdout, r.stderr)
        r = subprocess.run(["python", "-c",
            "import os\nos.execv('sh', ['sh', '-c', 'exit 4'])"], capture_output=True, text=True)
        assert r.returncode == 4, (r.returncode, r.stderr)
        r = subprocess.run(["python", "-c",
            "import os\ntry:\n os.execv('no-such-prog-xyz', ['x'])\nexcept OSError as e:\n print('OSError')"],
            capture_output=True, text=True)
        assert r.stdout == "OSError\n", (r.stdout, r.stderr)
        return "output, exit code 4, OSError for a missing program"
    step("os.exec* in a python child", t_exec)

    def t_fork():
        import errno
        try:
            os.fork()
        except OSError as e:
            assert e.errno == errno.ENOSYS and "Wii" in str(e), e
            return "OSError(ENOSYS): " + str(e.strerror)[:40]
        raise AssertionError("os.fork() did not raise")
    step("os.fork -> clear OSError", t_fork)

    def t_errors():
        for fn, exc in ((lambda: os.kill(99999, 0), ProcessLookupError),
                        (lambda: os.waitpid(99999, 0), ChildProcessError),
                        (lambda: os.spawnl(os.P_WAIT, "no-such-prog-xyz", "x"), OSError)):
            try:
                fn()
            except exc:
                continue
            raise AssertionError("no %s" % exc.__name__)
        return "ESRCH / ECHILD / OSError"
    step("error cases", t_errors)


_fork_state = {"counter": 100, "items": [1, 2, 3], "name": "parent"}


def test_fork():
    """Real os.fork(): the child is a copy-on-write copy of the whole interpreter.

    Every step is small on purpose: the first one that fails tells which layer
    (private data, heap, stack, thread/GIL state, wait/exit) is the broken one.
    Children never print (GX/terminal_print from another thread is unsafe): they
    report through their exit status and through a file on the card."""
    section("os.fork (real processes)")
    import traceback, os, sys, time

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    try:
        import wiitools as wt
    except Exception as e:
        fail("import wiitools", e)
        return
    if not wt.fork_available():
        print("  [SKIP] this program was not started as an emulated process")
        print("         (needs libogc with tuxedo and `make WII_FORK=1`)")
        return

    flag = os.path.join(sys.prefix, "tmp", "fork_test.txt")

    def child_run(fn):
        """fork(); the child runs fn() -> exit code; the parent returns the pid."""
        pid = os.fork()
        if pid == 0:
            code = 99
            try:
                code = fn() or 0
            except BaseException:
                code = 98
            finally:
                os._exit(code)
        return pid

    def reap(pid):
        p, st = os.waitpid(pid, 0)
        assert p == pid, (p, pid)
        return st

    def t_info():
        used, free = wt.heap_info()
        assert used > 0 and free > 0, (used, free)
        return "pid=%d heap used=%d KB free=%d KB cow=%s" % (
            os.getpid(), used // 1024, free // 1024, wt.fork_stats())
    step("private heap / pids", t_info)

    def t_exit_status():
        pid = child_run(lambda: 7)
        st = reap(pid)
        assert os.WIFEXITED(st) and os.WEXITSTATUS(st) == 7, hex(st)
        return "child pid=%d status 7" % pid
    step("fork + _exit(7) + waitpid", t_exit_status)

    def t_ids():
        me = os.getpid()
        pid = child_run(lambda: 0 if (os.getppid() == me and os.getpid() != me) else 1)
        st = reap(pid)
        assert os.WEXITSTATUS(st) == 0, hex(st)
        assert os.getpid() == me
        return "child has its own pid, ppid == %d" % me
    step("getpid/getppid in the child", t_ids)

    def t_globals():
        def child():
            _fork_state["counter"] += 1
            _fork_state["items"].append(4)
            _fork_state["name"] = "child"
            ok_ = (_fork_state["counter"] == 101 and _fork_state["items"] == [1, 2, 3, 4]
                   and _fork_state["name"] == "child")
            return 0 if ok_ else 1
        pid = child_run(child)
        st = reap(pid)
        assert os.WEXITSTATUS(st) == 0, "child did not see its own writes"
        assert _fork_state == {"counter": 100, "items": [1, 2, 3], "name": "parent"}, _fork_state
        return "parent untouched by the child"
    step("child writes are private (globals, list, dict)", t_globals)

    def t_parent_after():
        local = [10, 20, 30]
        def child():
            time.sleep(0.2)                       # let the parent write first
            return 0 if (local == [10, 20, 30] and _fork_state["counter"] == 100) else 1
        pid = child_run(child)
        local.append(40)
        _fork_state["counter"] = 555
        st = reap(pid)
        _fork_state["counter"] = 100
        assert os.WEXITSTATUS(st) == 0, "the parent's writes leaked into the child"
        return "child does not see later parent writes"
    step("parent writes after fork are invisible to the child", t_parent_after)

    def t_file():
        try:
            os.remove(flag)
        except OSError:
            pass
        os.makedirs(os.path.dirname(flag), exist_ok=True)
        def child():
            with open(flag, "w") as f:
                f.write("hello from the child " + "x" * 5000)
            return 0
        pid = child_run(child)
        st = reap(pid)
        assert os.WEXITSTATUS(st) == 0, hex(st)
        with open(flag) as f:
            data = f.read()
        os.remove(flag)
        assert data.startswith("hello from the child") and len(data) > 5000, len(data)
        return "%d bytes written by the child" % len(data)
    step("child writes a file (private buffer -> DMA bounce)", t_file)

    def t_many():
        pids = [child_run(lambda i=i: 10 + i) for i in range(3)]
        got = {}
        for _ in pids:
            p, st = os.wait()
            got[p] = os.WEXITSTATUS(st)
        assert sorted(got) == sorted(pids), (got, pids)
        assert sorted(got.values()) == [10, 11, 12], got
        return "3 children reaped by wait(): %s" % got
    step("3 children + os.wait()", t_many)

    def t_wnohang():
        pid = child_run(lambda: (time.sleep(0.3), 5)[1])
        r = os.waitpid(pid, os.WNOHANG)
        assert r == (0, 0), r
        st = reap(pid)
        assert os.WEXITSTATUS(st) == 5
        return "WNOHANG -> (0, 0) while it runs"
    step("waitpid(WNOHANG)", t_wnohang)

    def t_grandchild():
        def child():
            g = child_run(lambda: 33)
            st = reap(g)
            return os.WEXITSTATUS(st) + 1
        pid = child_run(child)
        st = reap(pid)
        assert os.WEXITSTATUS(st) == 34, hex(st)
        return "child forked a grandchild (33) -> 34"
    step("grandchild", t_grandchild)

    def t_echild():
        try:
            os.waitpid(-1, 0)
        except ChildProcessError:
            return "ECHILD"
        raise AssertionError("no ChildProcessError")
    step("wait without children -> ECHILD", t_echild)

    def t_thread_fork():
        import threading
        res = []
        def body():
            try:
                os.fork()
                res.append("forked")
            except OSError as e:
                res.append("OSError")
        t = threading.Thread(target=body)
        t.start()
        t.join()
        assert res == ["OSError"], res
        return "fork() in a thread -> OSError (its stack is not private)"
    step("fork from a non-main thread is refused", t_thread_fork)

    def t_thread_in_child():
        import threading
        def child():
            box = []
            t = threading.Thread(target=lambda: box.append(sum(range(1000))))
            t.start()
            t.join()
            return 0 if box == [499500] else 1
        pid = child_run(child)
        st = reap(pid)
        assert os.WEXITSTATUS(st) == 0, hex(st)
        return "a thread started in the child ran"
    step("threads inside a forked child", t_thread_in_child)

    import signal

    def sleeper():
        while True:
            time.sleep(0.01)

    def t_kill_exists():
        pid = child_run(lambda: (time.sleep(0.2), 0)[1])
        os.kill(pid, 0)
        reap(pid)
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return "kill(pid, 0) works while the child exists, ESRCH after wait"
        raise AssertionError("no ProcessLookupError for a reaped child")
    step("kill(pid, 0)", t_kill_exists)

    def t_sigkill():
        live0 = wt.fork_stats()[3]
        pid = child_run(sleeper)
        time.sleep(0.1)
        os.kill(pid, signal.SIGKILL)
        p, st = os.waitpid(pid, 0)
        assert p == pid and os.WIFSIGNALED(st) and os.WTERMSIG(st) == signal.SIGKILL, hex(st)
        assert wt.fork_stats()[3] <= live0 + 8, "memory of the killed child was not returned"
        return "SIGKILL: wait status says 'killed by signal 9', memory returned"
    step("os.kill(child, SIGKILL)", t_sigkill)

    def t_sigterm_default():
        pid = child_run(sleeper)
        time.sleep(0.1)
        os.kill(pid, signal.SIGTERM)
        p, st = os.waitpid(pid, 0)
        assert os.WIFSIGNALED(st) and os.WTERMSIG(st) == signal.SIGTERM, hex(st)
        return "SIGTERM without a handler ends the child 'by signal 15'"
    step("os.kill(child, SIGTERM), default action", t_sigterm_default)

    def t_sigterm_handler():
        def child():
            def handler(sig, frame):
                os._exit(40 + (sig == signal.SIGTERM))
            signal.signal(signal.SIGTERM, handler)
            sleeper()
        pid = child_run(child)
        time.sleep(0.2)
        os.kill(pid, signal.SIGTERM)
        st = reap(pid)
        assert os.WIFEXITED(st) and os.WEXITSTATUS(st) == 41, \
            "the Python handler did not run (wait status %#x)" % st
        return "the child's own SIGTERM handler ran (exit 41)"
    step("os.kill(child, SIGTERM), Python handler", t_sigterm_handler)

    def t_stats():
        cow, demand, total, live = wt.fork_stats()
        return "cow_breaks=%d demand=%d frames=%d live=%d" % (cow, demand, total, live)
    step("page statistics", t_stats)


def test_pipe():
    """os.pipe(): ring buffer behind a libsysbase device (dlfcn/wii_pipe.c).  The last
    steps use os.fork() (only when this program was started as an emulated process)."""
    section("os.pipe")
    import traceback, os, sys, time, stat, select, threading

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    def reap(pid):
        p, st = os.waitpid(pid, 0)
        assert p == pid, (p, pid)
        return st

    def t_basic():
        r, w = os.pipe()
        assert os.write(w, b"hello") == 5
        assert os.read(r, 100) == b"hello"
        assert stat.S_ISFIFO(os.fstat(r).st_mode)
        os.close(w)
        assert os.read(r, 10) == b"", "no EOF after the writer closed"
        os.close(r)
        return "write/read/EOF/fstat"
    step("basic pipe", t_basic)

    def t_fdopen():
        r, w = os.pipe()
        fw, fr = os.fdopen(w, "w"), os.fdopen(r, "r")
        fw.write("line one\nline two\n")
        fw.flush()
        a, b = fr.readline(), fr.readline()
        fw.close()
        c = fr.read()
        fr.close()
        assert (a, b, c) == ("line one\n", "line two\n", ""), (a, b, c)
        return "fdopen text mode"
    step("fdopen", t_fdopen)

    def t_dup():
        r, w = os.pipe()
        w2 = os.dup(w)
        os.close(w)
        os.write(w2, b"x")
        assert os.read(r, 5) == b"x"
        os.close(w2)
        assert os.read(r, 5) == b""
        os.close(r)
        return "dup keeps the write end open"
    step("dup", t_dup)

    def t_epipe():
        r, w = os.pipe()
        os.close(r)
        try:
            os.write(w, b"x")
        except BrokenPipeError:
            os.close(w)
            return "BrokenPipeError without readers"
        raise AssertionError("no EPIPE")
    step("EPIPE", t_epipe)

    def t_select():
        r, w = os.pipe()
        rl, wl, _ = select.select([r], [w], [], 0)
        assert rl == [] and wl == [w], (rl, wl)
        os.write(w, b"1")
        rl, _, _ = select.select([r], [], [], 1)
        assert rl == [r]
        p = select.poll()
        p.register(r, select.POLLIN)
        assert p.poll(0) == [(r, select.POLLIN)], p.poll(0)
        os.read(r, 1)
        os.close(w)
        rl, _, _ = select.select([r], [], [], 1)
        assert rl == [r], "EOF not readable"
        os.close(r)
        return "select and poll"
    step("select and poll", t_select)

    def t_threads():
        r, w = os.pipe()
        data = bytes(range(256)) * 400          # 100 KB > the 16 KB pipe buffer
        got = []
        def reader():
            while True:
                b = os.read(r, 4096)
                if not b:
                    break
                got.append(b)
        th = threading.Thread(target=reader)
        th.start()
        os.write(w, data)
        os.close(w)
        th.join()
        os.close(r)
        assert b"".join(got) == data, len(b"".join(got))
        return "100 KB between two threads"
    step("threads", t_threads)

    try:
        import wiitools as wt
        can_fork = wt.fork_available()
    except Exception:
        can_fork = False
    if not can_fork:
        print("  [SKIP] fork steps: this program was not started as an emulated process")
        return

    def t_fork_child_writes():
        r, w = os.pipe()
        pid = os.fork()
        if pid == 0:
            os.close(r)
            os.write(w, b"from child")
            os.close(w)
            os._exit(0)
        os.close(w)
        data = b""
        while True:
            b = os.read(r, 100)
            if not b:
                break
            data += b
        os.close(r)
        st = reap(pid)
        assert data == b"from child" and st == 0, (data, st)
        return "child -> parent"
    step("fork: child writes", t_fork_child_writes)

    def t_fork_both():
        p2c_r, p2c_w = os.pipe()
        c2p_r, c2p_w = os.pipe()
        pid = os.fork()
        if pid == 0:
            os.close(p2c_w)
            os.close(c2p_r)
            os.write(c2p_w, os.read(p2c_r, 100).upper())
            os._exit(0)
        os.close(p2c_r)
        os.close(c2p_w)
        os.write(p2c_w, b"ping")
        os.close(p2c_w)
        out = os.read(c2p_r, 100)
        assert os.read(c2p_r, 100) == b"", "no EOF after the child ended"
        os.close(c2p_r)
        st = reap(pid)
        assert out == b"PING" and st == 0, (out, st)
        return "parent <-> child"
    step("fork: both directions", t_fork_both)

    def t_fork_exit_no_close():
        r, w = os.pipe()
        pid = os.fork()
        if pid == 0:
            os.write(w, b"bye")
            os._exit(0)                       # never closes w
        os.close(w)
        assert os.read(r, 10) == b"bye"
        assert os.read(r, 10) == b"", "EOF expected once the child is gone"
        os.close(r)
        reap(pid)
        return "EOF when the writing child ends"
    step("fork: child ends without close", t_fork_exit_no_close)

    def t_kill_child():
        import signal
        r, w = os.pipe()
        pid = os.fork()
        if pid == 0:
            time.sleep(60)
            os._exit(0)
        os.close(w)
        os.kill(pid, signal.SIGKILL)
        reap(pid)
        assert os.read(r, 10) == b""
        os.close(r)
        return "SIGKILL releases the child's pipe ends"
    step("fork: killed child", t_kill_child)


def test_osext():
    """os functions the Wii lacks natively (Modules/_wii_osext.py, loaded through os.__getattr__)."""
    section("os extras (_wii_osext)")
    import traceback, os, sys, time, signal

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    def t_ids():
        assert (os.getuid(), os.geteuid(), os.getgid(), os.getegid()) == (1000,) * 4
        assert os.getgroups() == [1000] and os.getlogin() == "wii"
        assert os.getpgrp() == os.getpid() == os.getsid(0)
        os.setuid(0); os.setsid()
        return "uid %d pid %d" % (os.getuid(), os.getpid())
    step("ids", t_ids)

    def t_consts():
        assert os.EX_USAGE == 64 and os.WNOHANG == 1 and os.RTLD_NOW == 2 and os.PRIO_USER == 2
        assert not hasattr(os, "no_such_thing_xyz")
        return "constants and a missing name"
    step("constants", t_consts)

    def t_pread():
        p = sys.prefix + "/tmp/osext.bin"
        with open(p, "wb") as f:
            f.write(bytes(range(200)))
        fd = os.open(p, os.O_RDWR)
        assert os.pread(fd, 4, 10) == bytes([10, 11, 12, 13]) and os.lseek(fd, 0, 1) == 0
        os.pwrite(fd, b"ZZ", 3)
        a, b = bytearray(2), bytearray(2)
        assert os.preadv(fd, [a, b], 2) == 4 and bytes(a + b) == b"\x02ZZ\x05"
        out = os.open(p + ".2", os.O_RDWR | os.O_CREAT | os.O_TRUNC)
        assert os.sendfile(out, fd, 0, 1000) == 200
        assert os.copy_file_range(fd, out, 50, 100, 0) == 50
        assert os.pread(out, 3, 0) == os.pread(fd, 3, 100)
        os.posix_fallocate(out, 0, 500)
        assert os.fstat(out).st_size == 500
        os.close(fd); os.close(out)
        os.remove(p); os.remove(p + ".2")
        return "pread/pwrite/preadv/sendfile/copy_file_range/posix_fallocate"
    step("positioned I/O", t_pread)

    def t_term():
        s = os.get_terminal_size()
        assert s.columns > 10 and s.lines > 5, s
        import shutil
        # shutil asks sys.__stdout__.fileno() and may answer with its 80x24 fallback: only check it works
        assert shutil.get_terminal_size().columns > 0
        return "%dx%d" % (s.columns, s.lines)
    step("get_terminal_size", t_term)

    def t_statvfs():
        v = os.statvfs(sys.prefix)
        assert v.f_bsize > 0 and v.f_blocks > 0 and v.f_bfree <= v.f_blocks, v
        fd = os.open(sys.prefix + "/tmp/osext.v", os.O_RDWR | os.O_CREAT)
        w = os.fstatvfs(fd)
        os.close(fd); os.remove(sys.prefix + "/tmp/osext.v")
        assert w.f_blocks == v.f_blocks
        return "%d MB total, %d MB free" % (v.f_blocks * v.f_frsize >> 20, v.f_bavail * v.f_frsize >> 20)
    step("statvfs / fstatvfs", t_statvfs)

    def t_nice():
        assert os.getpriority(os.PRIO_PROCESS, 0) == 0
        assert os.nice(5) == 5 and os.getpriority(os.PRIO_PROCESS, 0) == 5
        os.setpriority(os.PRIO_PROCESS, 0, -3)
        assert os.nice(0) == -3
        os.setpriority(os.PRIO_PROCESS, 0, 0)
        return "nice/getpriority/setpriority (calling thread priority follows)"
    step("nice", t_nice)

    def t_misc():
        assert os.getloadavg() == (0.0, 0.0, 0.0)
        assert os.confstr("CS_PATH") == "/bin:/usr/bin"
        assert os.major(os.makedev(8, 3)) == 8 and os.minor(os.makedev(8, 3)) == 3
        assert os.sysconf("SC_PAGE_SIZE") == 4096 and os.cpu_count() == 1
        return "loadavg/confstr/makedev/sysconf/cpu_count"
    step("misc", t_misc)

    def t_memfd():
        import stat
        fd = os.memfd_create("test", os.MFD_CLOEXEC)
        assert os.write(fd, b"hello world") == 11
        assert os.lseek(fd, 0, os.SEEK_SET) == 0 and os.read(fd, 100) == b"hello world"
        assert os.fstat(fd).st_size == 11 and stat.S_ISREG(os.fstat(fd).st_mode)
        os.ftruncate(fd, 5)
        assert os.pread(fd, 100, 0) == b"hello"
        os.pwrite(fd, b"X", 8)                       # a gap is filled with zeros
        assert os.pread(fd, 100, 0) == b"hello\0\0\0X"
        d = os.dup(fd)
        os.lseek(d, 0, os.SEEK_SET)
        assert os.read(fd, 2) == b"he", "dup shares the file offset"
        os.close(fd)
        assert os.pread(d, 5, 0) == b"hello", "data survives the first close"
        big = bytes(range(256)) * 1024               # 256 KB: the buffer has to grow
        os.lseek(d, 0, os.SEEK_SET)
        os.write(d, big)
        assert os.pread(d, 16, 100000) == big[100000:100016]
        os.close(d)
        try:
            os.memfd_create("x", 0x10)               # an unknown flag
        except OSError:
            pass
        else:
            raise AssertionError("bad flags accepted")
        f = os.fdopen(os.memfd_create("t"), "w+")
        f.write("line1\nline2\n")
        f.seek(0)
        assert f.readlines() == ["line1\n", "line2\n"]
        f.close()
        return "write/seek/read/ftruncate/dup/256 KB/fdopen"
    step("memfd_create", t_memfd)

    def t_sched():
        assert os.sched_getscheduler(0) == os.SCHED_OTHER
        assert os.sched_getparam(0).sched_priority == 0
        assert os.sched_get_priority_min(os.SCHED_FIFO) == 1
        assert os.sched_get_priority_max(os.SCHED_RR) == 99
        assert os.sched_get_priority_max(os.SCHED_OTHER) == 0
        os.sched_setscheduler(0, os.SCHED_FIFO, os.sched_param(5))
        assert os.sched_getscheduler(os.getpid()) == os.SCHED_FIFO
        assert os.sched_getparam(0) == os.sched_param(5)
        os.sched_setparam(0, os.sched_param(7))
        assert os.sched_getparam(0).sched_priority == 7
        for bad in (lambda: os.sched_setscheduler(0, os.SCHED_OTHER, os.sched_param(3)),
                    lambda: os.sched_get_priority_max(99),
                    lambda: os.sched_setaffinity(0, [1])):
            try:
                bad()
            except OSError:
                pass
            else:
                raise AssertionError("bad argument accepted")
        os.sched_setscheduler(0, os.SCHED_OTHER, os.sched_param(0))
        assert os.sched_getaffinity(0) == {0}
        os.sched_setaffinity(0, [0])
        assert 0 < os.sched_rr_get_interval(0) < 1
        return "policy/param/limits/affinity/rr_interval"
    step("sched_*", t_sched)

    def t_getrandom():
        a, b = os.getrandom(16), os.getrandom(16, os.GRND_NONBLOCK)
        assert len(a) == 16 and len(b) == 16 and a != b
        assert os.getrandom(0) == b""
        try:
            os.getrandom(-1)
        except ValueError:
            pass
        else:
            raise AssertionError("negative size accepted")
        return "16 bytes, flags, errors"
    step("getrandom", t_getrandom)

    def t_eventfd():
        import select
        fd = os.eventfd(3, os.EFD_NONBLOCK)
        assert os.eventfd_read(fd) == 3
        try:
            os.eventfd_read(fd)
        except OSError as e:
            assert e.errno == 11, e              # EAGAIN: counter is 0
        else:
            raise AssertionError("read of an empty counter did not fail")
        os.eventfd_write(fd, 5)
        os.eventfd_write(fd, 7)
        r, w, x = select.select([fd], [], [], 0)
        assert r == [fd], (r, w, x)
        assert os.eventfd_read(fd) == 12
        r, w, x = select.select([fd], [], [], 0)
        assert r == [], r
        os.close(fd)
        sem = os.eventfd(2, os.EFD_SEMAPHORE | os.EFD_NONBLOCK)
        assert (os.eventfd_read(sem), os.eventfd_read(sem)) == (1, 1)
        os.close(sem)
        blk = os.eventfd(0)                      # blocking: a thread wakes the reader up
        import threading
        threading.Timer(0.2, os.eventfd_write, (blk, 9)).start()
        t0 = time.time()
        assert os.eventfd_read(blk) == 9
        assert time.time() - t0 >= 0.1
        os.close(blk)
        return "counter/nonblock/select/semaphore/blocking read"
    step("eventfd", t_eventfd)

    try:
        import wiitools as wt
        can_fork = wt.fork_available()
    except Exception:
        can_fork = False
    if not can_fork:
        print("  [SKIP] killpg / wait4 steps: needs os.fork()")
        return

    def t_killpg():
        pid = os.fork()
        if pid == 0:
            time.sleep(60)
            os._exit(0)
        os.killpg(pid, signal.SIGKILL)
        p, st, ru = os.wait4(pid, 0)
        assert p == pid and os.WIFSIGNALED(st) and os.WTERMSIG(st) == 9, (p, st)
        return "killpg + wait4 (killed by signal 9)"
    step("killpg / wait4", t_killpg)

    def t_waitid():
        pid = os.fork()
        if pid == 0:
            os._exit(7)
        r = os.waitid(os.P_PID, pid, os.WEXITED)
        assert (r.si_pid, r.si_status, r.si_code) == (pid, 7, os.CLD_EXITED), r
        pid = os.fork()
        if pid == 0:
            time.sleep(60)
            os._exit(0)
        assert os.waitid(os.P_PID, pid, os.WEXITED | os.WNOHANG) is None
        os.kill(pid, signal.SIGKILL)
        r = os.waitid(os.P_ALL, 0, os.WEXITED)
        assert (r.si_pid, r.si_status, r.si_code) == (pid, 9, os.CLD_KILLED), r
        return "waitid exited/WNOHANG/killed"
    step("waitid", t_waitid)

    def t_memfd_fork():
        fd = os.memfd_create("shared")
        pid = os.fork()
        if pid == 0:
            os.pwrite(fd, b"child was here", 0)
            os.close(fd)
            os._exit(0)
        assert os.waitpid(pid, 0)[1] == 0
        assert os.pread(fd, 100, 0) == b"child was here", "memfd is shared with the child"
        os.close(fd)
        return "memfd shared between parent and child; the child's close keeps it alive"
    step("memfd_create + fork", t_memfd_fork)


def test_fork_diag():
    """Measures HOW os.fork() behaves and prints plain statements: copy or move, shared or
    copied pages (COW), cost of one fork, whether parent and children overlap in time or are
    preempted, and whether the memory comes back.  One menu entry, everything at once.
    Children never print; they leave timestamps in files under {prefix}/tmp."""
    section("os.fork diagnosis")
    import traceback, os, sys, time

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    try:
        import wiitools as wt
    except Exception as e:
        fail("import wiitools", e)
        return
    if not wt.fork_available():
        print("  [SKIP] this program was not started as an emulated process")
        return

    tmpdir = os.path.join(sys.prefix, "tmp")
    os.makedirs(tmpdir, exist_ok=True)
    clock = time.time

    def child_run(fn):
        pid = os.fork()
        if pid == 0:
            code = 99
            try:
                code = fn() or 0
            except BaseException:
                code = 98
            finally:
                os._exit(code)
        return pid

    def reap(pid):
        p, st = os.waitpid(pid, 0)
        assert p == pid, (p, pid)
        return os.WEXITSTATUS(st)

    marker = {"value": "before-fork", "blob": bytearray(300 * 1024)}   # 75 pages of data

    def t_copy_not_move():
        me = os.getpid()
        def child():
            same = marker["value"] == "before-fork"
            marker["value"] = "child"
            for i in range(0, len(marker["blob"]), 4096):
                marker["blob"][i] = 1
            return 0 if (same and os.getpid() != me) else 1
        pid = child_run(child)
        alive = os.getpid() == me and marker["value"] == "before-fork"
        rc = reap(pid)
        assert rc == 0, "the child did not start from the parent's data"
        assert alive and marker["value"] == "before-fork" and marker["blob"][0] == 0, \
            "the parent lost or changed its data"
        return "COPIED: parent and child both exist (pid %d, child %d), both started with the same data, " \
               "the child's writes did not reach the parent" % (me, pid)
    step("copy or move?", t_copy_not_move)

    def t_cost():
        c0 = wt.fork_stats()
        t0 = clock()
        pid = os.fork()
        if pid == 0:
            os._exit(0)
        t1 = clock()
        c1 = wt.fork_stats()
        reap(pid)
        c2 = wt.fork_stats()
        new_frames = c1[2] - c0[2]
        mode = "COPY-ON-WRITE (pages are shared until written)" if new_frames < 200 else \
               "EAGER COPY (every page copied at fork, this is what Dolphin does)"
        used, free = wt.heap_info()
        return "%s; fork() took %.0f ms, %d new frames (= %d KB), heap in use %d KB; " \
               "frames after wait: live %d -> %d" % (mode, (t1 - t0) * 1000, new_frames,
                                                       new_frames * 4, used // 1024, c0[3], c2[3])
    step("cost of one fork and page sharing", t_cost)

    def t_cow_breaks():
        c0 = wt.fork_stats()
        def child():
            blob = marker["blob"]
            for i in range(0, len(blob), 4096):
                blob[i] = 2
            return 0
        pid = child_run(child)
        reap(pid)
        c1 = wt.fork_stats()
        breaks = c1[0] - c0[0]
        if breaks > 0:
            return "child writing 75 pages -> %d COW page copies (pages really were shared)" % breaks
        return "0 COW page copies: the pages were already copied at fork (no copy-on-write on this CPU/emulator)"
    step("copy-on-write breaks", t_cow_breaks)

    def timeline(tag, work, nproc):
        """parent + nproc children run work(path) at the same time; returns merged samples."""
        paths = []
        pids = []
        for k in range(nproc):
            path = os.path.join(tmpdir, "fork_diag_%s_%d.txt" % (tag, k + 1))
            paths.append(path)
            pids.append(child_run(lambda p=path: work(p)))
        ppath = os.path.join(tmpdir, "fork_diag_%s_0.txt" % tag)
        paths.insert(0, ppath)
        work(ppath)
        for pid in pids:
            reap(pid)
        samples = []
        spans = []
        for k, path in enumerate(paths):
            with open(path) as f:
                ts = [float(x) for x in f.read().split()]
            os.remove(path)
            samples += [(t, k) for t in ts]
            spans.append((min(ts), max(ts), len(ts)))
        samples.sort()
        switches = sum(1 for a, b in zip(samples, samples[1:]) if a[1] != b[1])
        overlap = max(s[0] for s in spans) < min(s[1] for s in spans)
        return switches, overlap, spans

    def work_sleep(path):
        ts = []
        for _ in range(25):
            ts.append(clock())
            time.sleep(0.02)
        with open(path, "w") as f:
            f.write(" ".join("%.4f" % t for t in ts))

    def work_busy(path):
        ts = []
        end = clock() + 1.5
        while clock() < end:
            x = 0
            for i in range(1500):
                x += i * i
            ts.append(clock())
        with open(path, "w") as f:
            f.write(" ".join("%.4f" % t for t in ts))

    def t_overlap():
        sw, ov, spans = timeline("sleep", work_sleep, 2)
        assert ov, "the three processes did not run during the same time span"
        return "3 processes sleeping in turns: they ran in the SAME time span, %d hand-overs between them " \
               "(concurrent: yes)" % sw
    step("concurrent? (processes that sleep)", t_overlap)

    def t_preempt():
        sw, ov, spans = timeline("busy", work_busy, 2)
        n = [s[2] for s in spans]
        if sw >= 6:
            verdict = "the scheduler SWITCHES between busy processes (time slicing): %d hand-overs" % sw
        else:
            verdict = ("the processes ran one after the other: only %d hand-over(s). The CPU is " % sw +
                       "cooperative at equal priority: a process that never blocks keeps it")
        return "3 busy processes for ~1.5 s each; loops done parent/child1/child2 = %d/%d/%d; %s" % (
            n[0], n[1], n[2], verdict)
    step("parallel? (processes that compute)", t_preempt)

    def t_cpu_share():
        t0 = clock()
        for i in range(60000):
            pass
        alone = clock() - t0
        def child():
            for i in range(60000):
                pass
            return 0
        t0 = clock()
        pid = child_run(child)
        for i in range(60000):
            pass
        reap(pid)
        both = clock() - t0
        ratio = both / alone if alone > 0 else 0
        if ratio < 1.4:
            return "same work in 2 processes took %.2fx the time of 1: REAL parallelism" % ratio
        return "same work in 2 processes took %.2fx the time of 1: no parallelism, one CPU shared " \
               "(the Wii has a single core)" % ratio
    step("speed-up with two processes", t_cpu_share)

    def t_frames_back():
        c0 = wt.fork_stats()
        pids = [child_run(lambda: 0) for _ in range(3)]
        peak = wt.fork_stats()[3]
        for pid in pids:
            reap(pid)
        c1 = wt.fork_stats()
        assert c1[3] <= c0[3] + 8, "frames were not given back: %d -> %d" % (c0[3], c1[3])
        return "3 children: live frames %d -> peak %d -> %d after wait (memory returned)" % (
            c0[3], peak, c1[3])
    step("memory is returned after wait", t_frames_back)

    def t_summary():
        used, free = wt.heap_info()
        cow, demand, total, live = wt.fork_stats()
        return "pid %s, private heap %d KB used / %d KB left; pages: %d first-touch faults, " \
               "%d COW copies, %d frames live" % (os.getpid(), used // 1024, free // 1024, demand, cow, live)
    step("summary", t_summary)


def test_mmu():
    """Private address spaces per thread (wiitools.mmu_*): same effective address,
    different memory per thread; fork = copy of a space."""
    section("MMU address spaces")
    import traceback, errno
    if w.fork_available():
        print("  [SKIP] this program runs as an emulated process (os.fork): the window at")
        print("         0x10000000 holds Python's own data and heap, so threads cannot be")
        print("         attached to other spaces (mmu_attach -> EPERM) and mmu_ea_* is unsafe.")
        print("         Build with `make WII_FORK=0` to run this test.")
        return

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    if not w.mmu_available():
        ok("mmu_available", "not supported by this libogc - skipped")
        return

    def run_thread(space, pattern, result, rounds=100):
        """Thread body: attach, write own pattern, sleep (-> thread switches),
        verify after every switch, detach."""
        w.mmu_attach(space)
        try:
            bad = 0
            for i in range(rounds):
                data = (pattern + str(i)).encode()
                w.mmu_ea_write(0, data)
                time.sleep(0.001)
                if w.mmu_ea_read(0, len(data)) != data:
                    bad += 1
            result["bad"] = bad
            result["final"] = w.mmu_ea_read(0, 8)
        except Exception as e:
            result["err"] = repr(e)
        finally:
            w.mmu_detach()

    spaces = []

    def t_basic():
        s = w.mmu_space_new(2)
        spaces.append(s)
        w.mmu_write(s, 4090, b"crossing")            # spans the page border
        assert w.mmu_read(s, 4090, 8) == b"crossing"
        assert w.mmu_read(s, 0, 4) == b"\0\0\0\0"
        return "space %d" % s
    step("new / write / read across a page border", t_basic)

    def t_not_attached():
        try:
            w.mmu_ea_read(0, 4)
        except OSError as e:
            assert e.errno == errno.ENXIO, e
            assert w.mmu_current() == -1
            return "ENXIO"
        raise AssertionError("no error")
    step("effective address needs attach", t_not_attached)

    def t_two_threads():
        a = w.mmu_space_new(1)
        b = w.mmu_space_new(1)
        spaces.extend([a, b])
        ra, rb = {}, {}
        ta = threading.Thread(target=run_thread, args=(a, "AAAA", ra))
        tb = threading.Thread(target=run_thread, args=(b, "BBBB", rb))
        ta.start(); tb.start(); ta.join(); tb.join()
        assert "err" not in ra and "err" not in rb, (ra, rb)
        assert ra["bad"] == 0 and rb["bad"] == 0, (ra, rb)
        assert ra["final"].startswith(b"AAAA") and rb["final"].startswith(b"BBBB")
        assert w.mmu_read(a, 0, 4) == b"AAAA" and w.mmu_read(b, 0, 4) == b"BBBB"
        return "same address, own data"
    step("two threads, same address, own memory", t_two_threads)

    def t_fork():
        parent = w.mmu_space_new(1)
        spaces.append(parent)
        w.mmu_write(parent, 0, b"parent-data")
        child = w.mmu_space_fork(parent)
        spaces.append(child)
        assert w.mmu_read(child, 0, 11) == b"parent-data"
        r = {}
        t = threading.Thread(target=run_thread, args=(child, "KID_", r, 20))
        t.start(); t.join()
        assert "err" not in r and r["bad"] == 0, r
        assert w.mmu_read(parent, 0, 11) == b"parent-data"      # untouched
        assert w.mmu_read(child, 0, 4) == b"KID_"
        return "child diverged, parent untouched"
    step("fork = copy of a space", t_fork)

    def t_busy_and_free():
        s = w.mmu_space_new(1)
        spaces.append(s)
        started, release = threading.Event(), threading.Event()

        def holder():
            w.mmu_attach(s)
            try:
                started.set()
                release.wait(10)
            finally:
                w.mmu_detach()
        t = threading.Thread(target=holder)
        t.start()
        assert started.wait(10)
        try:
            w.mmu_space_free(s)
            raise AssertionError("freed while attached")
        except OSError as e:
            assert e.errno == errno.EBUSY, e
        release.set(); t.join()
        w.mmu_space_free(s)
        spaces.remove(s)
        return "EBUSY while attached, freed afterwards"
    step("free refuses an attached space", t_busy_and_free)

    def t_errors():
        for fn, args in ((w.mmu_read, (999, 0, 4)), (w.mmu_space_new, (0,)),
                         (w.mmu_space_new, (4097,)), (w.mmu_read, (spaces[0], 8190, 8))):
            try:
                fn(*args)
            except OSError:
                continue
            raise AssertionError("no error for %s%r" % (fn.__name__, args))
        return "bad id / pages / range rejected"
    step("error cases", t_errors)

    def t_cleanup():
        for s in list(spaces):
            w.mmu_space_free(s)
        spaces.clear()
        # after the last space the MMU state is restored; a new one works again
        s = w.mmu_space_new(1)
        w.mmu_space_free(s)
        return "all freed, MMU state restored"
    step("free all spaces", t_cleanup)


def test_paths():
    """sd:/ and usb:/ must behave like drives (wiipath.py): no 'sd:/sd:/x'."""
    section("paths")
    import traceback, os, pathlib, subprocess

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    def eq(got, want):
        assert got == want, "got %r, want %r" % (got, want)
        return repr(got)

    step("wiipath module is installed",
         lambda: eq(getattr(sys.modules.get("wiipath"), "__file__", None) is not None, True))
    step("isabs('sd:/x') / isabs('sd:x')",
         lambda: (eq(os.path.isabs("sd:/x"), True), eq(os.path.isabs("sd:x"), False))[0])
    step("abspath('sd:/python/main2.py') unchanged",
         lambda: eq(os.path.abspath("sd:/python/main2.py"), "sd:/python/main2.py"))
    step("join('sd:/', 'sd:/python/x')",
         lambda: eq(os.path.join("sd:/", "sd:/python/x"), "sd:/python/x"))
    step("dirname/basename('sd:/python/main2.py')",
         lambda: eq((os.path.dirname("sd:/python/main2.py"), os.path.basename("sd:/python/main2.py")),
                    ("sd:/python", "main2.py")))
    step("normpath('sd:/a/../../b')",
         lambda: eq(os.path.normpath("sd:/a/../../b"), "sd:/b"))
    step("relative path gets the cwd drive", lambda: eq(
        os.path.abspath("x.py"), os.path.join(os.getcwd(), "x.py")))
    step("pathlib: Path('sd:/python/x.py').is_absolute()",
         lambda: eq(pathlib.Path("sd:/python/x.py").is_absolute(), True))
    step("pathlib: absolute() / resolve() keep sd:/",
         lambda: eq((str(pathlib.Path("sd:/python/x.py").absolute()),
                     str(pathlib.Path("sd:/python/../python/x.py").resolve())),
                    ("sd:/python/x.py", "sd:/python/x.py")))
    step("open() through os.path.abspath",
         lambda: eq(os.path.exists(os.path.abspath(sys.prefix + "/lib")), True))

    def t_child():
        # a sub-interpreter gets the same patches (sys._wii_patch_src)
        r = subprocess.run([sys.executable, "-c",
                            "import os, pathlib; "
                            "print(os.path.abspath('sd:/python/x.py'), "
                            "pathlib.Path('sd:/python/x.py').is_absolute())"],
                           capture_output=True, text=True)
        assert r.returncode == 0, (r.returncode, r.stderr[-300:])
        return eq(r.stdout.strip(), "sd:/python/x.py True")
    step("same in a python child (sub-interpreter)", t_child)


def test_stress():
    """Hostile children and a hostile main interpreter.  Everything here must be
    CONTAINED: the parent keeps running and reports a sane result.  (Faults that
    cannot be contained - CPU exceptions in a child thread - are in the separate
    'DANGER' menu entries.)"""
    section("stress")
    import traceback, time, subprocess, threading, gc

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    PY = sys.executable
    PIPE, DEVNULL = subprocess.PIPE, subprocess.DEVNULL

    def run_py(code, timeout=None, **kw):
        return subprocess.run([PY, "-c", code], capture_output=True, text=True,
                              timeout=timeout, **kw)

    def must_time_out(code, timeout, limit, **kw):
        """A child that never ends: run(timeout=) must raise TimeoutExpired, kill
        the child and return control within `limit` seconds."""
        t0 = time.monotonic()
        try:
            run_py(code, timeout=timeout, **kw)
        except subprocess.TimeoutExpired:
            pass
        else:
            raise AssertionError("no TimeoutExpired")
        dt = time.monotonic() - t0
        assert dt < limit, "took %.1fs" % dt
        return "TimeoutExpired, child killed, back after %.1fs" % dt

    # ---- children that never come back --------------------------------------
    step("child: while True: pass + timeout",
         lambda: must_time_out("while True: pass", 2, 10))
    step("child: time.sleep(forever) + timeout",
         lambda: must_time_out("import time; time.sleep(10**6)", 2, 10))
    step("child: lock deadlock + timeout",
         lambda: must_time_out(
             "import threading; l = threading.Lock(); l.acquire(); l.acquire()", 2, 10))
    step("child: endless output captured + timeout",
         lambda: must_time_out("while True: print('x' * 500)", 2, 10))

    def t_stdin_block():
        p = subprocess.Popen([PY, "-c", "input()"], stdin=PIPE, stdout=DEVNULL,
                             stderr=DEVNULL)
        time.sleep(0.6)
        assert p.poll() is None
        t0 = time.monotonic()
        p.kill()
        rc = p.wait(timeout=10)
        assert rc == -9, rc
        return "killed while blocked in input(), %.2fs" % (time.monotonic() - t0)
    step("child: blocked in input() + kill", t_stdin_block)

    def t_thread_left():
        code = ("import threading, time\n"
                "threading.Thread(target=time.sleep, args=(10**6,)).start()\n"
                "print('main done')")
        t0 = time.monotonic()
        try:
            r = run_py(code, timeout=6)
            how = "rc=%d, stdout=%r" % (r.returncode, r.stdout.strip())
        except subprocess.TimeoutExpired:
            how = "TimeoutExpired (thread kept the child alive), killed"
        dt = time.monotonic() - t0
        assert dt < 20, "took %.1fs" % dt
        return "%s after %.1fs" % (how, dt)
    step("child: leaves a non-daemon thread running", t_thread_left)

    # ---- children that fail loudly ------------------------------------------
    def t_memerr():
        r = run_py("try:\n    bytearray(10**9)\nexcept (MemoryError, OverflowError) as e:\n"
                   "    print(type(e).__name__)\n")
        assert r.returncode == 0 and ("MemoryError" in r.stdout or "OverflowError" in r.stdout), r
        return r.stdout.strip()
    step("child: one huge allocation -> MemoryError caught", t_memerr)

    def t_recursion():
        r = run_py("def f(): f()\nf()")
        assert r.returncode == 1 and "RecursionError" in r.stderr, (r.returncode, r.stderr[-200:])
        return "rc=1, RecursionError reported"
    step("child: endless recursion -> RecursionError", t_recursion)

    def t_exc():
        r = run_py("raise ValueError('boom')")
        assert r.returncode == 1 and "ValueError: boom" in r.stderr
        return "rc=1, traceback on stderr"
    step("child: uncaught exception", t_exc)

    def t_os_exit():
        r = run_py("import os; os._exit(3)")
        assert r.returncode == 3, r.returncode
        return "os._exit(3) ended only the child (rc=3)"
    step("child: os._exit() must not end the whole Wii", t_os_exit)

    def t_os_abort():
        r = run_py("import os; os.abort()")
        assert r.returncode == 134, r.returncode
        return "os.abort() ended only the child (rc=134)"
    step("child: os.abort() must not end the whole Wii", t_os_abort)

    def t_env_leak():
        cwd0, env0 = os.getcwd(), dict(os.environ)
        r = run_py("import os\nos.chdir('sd:/')\nos.environ['STRESS_LEAK'] = '1'\n"
                   "os.environ.pop('HOME', None)\nprint(os.getcwd())")
        assert r.returncode == 0, r.stderr[-200:]
        assert os.getcwd() == cwd0, "cwd leaked: %r -> %r" % (cwd0, os.getcwd())
        assert "STRESS_LEAK" not in os.environ, "environment leaked"
        assert dict(os.environ) == env0, "environment changed"
        return "child chdir/environ did not leak into the parent"
    step("child: chdir / environ must not leak into the parent", t_env_leak)

    # ---- many children --------------------------------------------------------
    def t_parallel():
        procs = [subprocess.Popen([PY, "-c", "import time; time.sleep(0.3); print(7)"],
                                  stdout=PIPE, text=True) for _ in range(4)]
        outs = [p.communicate(timeout=60)[0].strip() for p in procs]
        assert outs == ["7"] * 4 and all(p.returncode == 0 for p in procs), outs
        return "4 python children at the same time, all rc=0"
    step("4 python children in parallel", t_parallel)

    def t_nested():
        path = sys.prefix + "/tmp/_stress_nest.py"
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write("import subprocess, sys\n"
                    "d = int(sys.argv[1])\n"
                    "if d == 0:\n"
                    "    print('leaf'); sys.exit(0)\n"
                    "r = subprocess.run([sys.executable, sys.argv[0], str(d - 1)],\n"
                    "                   capture_output=True, text=True)\n"
                    "print('L%d <- %s' % (d, r.stdout.strip()))\n"
                    "sys.stderr.write(r.stderr)   # show why a grandchild failed\n"
                    "sys.exit(r.returncode)\n")
        r = subprocess.run([PY, path, "2"], capture_output=True, text=True, timeout=120)
        os.remove(path)
        assert r.returncode == 0 and r.stdout.strip() == "L2 <- L1 <- leaf", (r.returncode, r.stdout, r.stderr[-300:])
        return r.stdout.strip()
    step("a child starts a child that starts a child", t_nested)

    def t_leak():
        base = w.mem_free()["usable"]
        for _ in range(20):
            subprocess.run([PY, "-c", "pass"], capture_output=True)
        gc.collect()
        grown = base - w.mem_free()["usable"]
        print("    memory used by 20 finished children: %.2f MB" % (grown / 1048576.0))
        assert grown < 6 * 1048576, "%.1f MB not given back" % (grown / 1048576.0)
        return "%.2f MB kept after 20 children" % (grown / 1048576.0)
    step("20 children in a row: no memory leak", t_leak)

    # ---- native (ELF) children --------------------------------------------------
    def t_too_many():
        procs, err = [], None
        try:
            for _ in range(24):
                procs.append(subprocess.Popen(["spin", "read"], stdin=PIPE,
                                              stdout=DEVNULL, stderr=DEVNULL))
        except OSError as e:
            err = e
        n = len(procs)
        for p in procs:
            p.kill()
        rcs = [p.wait(timeout=20) for p in procs]
        # the program is started on the process's own thread, so the limit is
        # normally reported as exit status 126 ("cannot execute"), not by Popen()
        refused = [rc for rc in rcs if rc == 126]
        assert err is not None or refused, "no limit hit with %d programs: %s" % (n, rcs)
        assert all(rc in (-9, 126) for rc in rcs), rcs
        return "limit hit (%s), %d of %d refused, all ended" % (
            err if err is not None else "reported as rc=126", len(refused), n)
    step("too many native programs -> clean OSError", t_too_many)

    def t_elf_mem():
        base = w.mem_free()["usable"]
        r = subprocess.run(["stress", "mem"], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0 and "allocated" in r.stdout, (r.returncode, r.stdout, r.stderr)
        back = base - w.mem_free()["usable"]
        assert back < 2 * 1048576, "%.1f MB not freed" % (back / 1048576.0)
        return r.stdout.strip()
    step("native child allocates until malloc fails", t_elf_mem)

    def t_elf_flood():
        r = subprocess.run(["stress", "flood"], capture_output=True, timeout=120)
        assert r.returncode == 0 and len(r.stdout) > 1000000, (r.returncode, len(r.stdout))
        return "1 MB through the ring buffers: %d bytes" % len(r.stdout)
    step("native child floods stdout (1 MB)", t_elf_flood)

    # ---- the main interpreter itself ------------------------------------------
    def t_main_recursion():
        def f():
            f()
        try:
            f()
        except RecursionError:
            pass
        else:
            raise AssertionError
        x = []
        for _ in range(100000):
            x = [x]
        try:
            repr(x)
        except RecursionError:
            return "RecursionError for endless recursion and for repr() of a 100000-deep list"
        raise AssertionError("repr did not raise")
    step("main: RecursionError is caught", t_main_recursion)

    def t_main_memory():
        try:
            bytes(10**9)
        except (MemoryError, OverflowError) as e:
            return type(e).__name__ + " caught, interpreter still fine"
        raise AssertionError
    step("main: huge allocation -> MemoryError caught", t_main_memory)

    def t_main_misc():
        results = []
        for expr in ("1 / 0", "int('9' * 5000)", "[][1]", "{}['k']", "None + 1",
                     "'x'.encode('nope')", "open('sd:/definitely/not/here')",
                     "__import__('no_such_module_xyz')"):
            try:
                eval(expr)
            except Exception as e:
                results.append(type(e).__name__)
            else:
                raise AssertionError(expr)
        try:
            raise KeyboardInterrupt
        except KeyboardInterrupt:
            results.append("KeyboardInterrupt")
        return ", ".join(results)
    step("main: exceptions are caught", t_main_misc)

    def t_main_threads():
        errors = []
        old = threading.excepthook
        threading.excepthook = lambda a: errors.append(a.exc_type.__name__)
        try:
            def boom():
                raise RuntimeError("in thread")
            t = threading.Thread(target=boom)
            t.start()
            t.join()
            for _ in range(60):                 # thread slots must be recycled
                t = threading.Thread(target=lambda: None)
                t.start()
                t.join()
            ts = [threading.Thread(target=time.sleep, args=(0.3,)) for _ in range(30)]
            for t in ts:
                t.start()
            for t in ts:
                t.join()
        finally:
            threading.excepthook = old
        assert errors == ["RuntimeError"], errors
        return "exception in a thread reported; 61 sequential + 30 parallel threads ok"
    step("main: thread exception + many threads", t_main_threads)

    def t_main_gc():
        for _ in range(3):
            objs = []
            for _ in range(20000):
                a, b = [], []
                a.append(b)
                b.append(a)
                objs.append(a)
            del objs
            gc.collect()
        return "60000 reference cycles collected"
    step("main: reference cycles are collected", t_main_gc)

    def t_alive():
        r = subprocess.run(["echo", "alive"], capture_output=True, text=True)
        assert r.stdout == "alive\n", r
        m = w.mem_free()
        return "still alive, usable memory %.1f MB" % (m["usable"] / 1048576.0)
    step("everything still works afterwards", t_alive)


def test_danger(kind):
    """Faults that are NOT contained: a CPU exception in a child thread makes
    libogc print its crash dump and stop the WHOLE console.  Run these on purpose
    to see what happens.  The log shows the last step reached."""
    section("DANGER " + kind)
    import subprocess
    PY = sys.executable
    cases = {
        "heap": ("python child uses ALL memory (until MemoryError, then keeps going)",
                 [PY, "-c", "c = []\nwhile True: c.append(bytearray(1 << 20))"]),
        "cstack": ("python child: C stack overflow (repr of a 300000-deep list, huge recursion limit)",
                   [PY, "-c", "import sys\nsys.setrecursionlimit(10**8)\nx = []\n"
                              "for _ in range(300000): x = [x]\nrepr(x)"]),
        "ctypes": ("python child reads address 0 with ctypes",
                   [PY, "-c", "import ctypes; print(ctypes.string_at(0))"]),
        "segv": ("native child writes through a NULL pointer", ["stress", "segv"]),
        "stack": ("native child: infinite recursion (stack overflow)", ["stress", "stack"]),
        "illegal": ("native child jumps to an illegal instruction", ["stress", "illegal"]),
    }
    desc, cmd = cases[kind]
    print("  " + desc)
    print("  EXPECTED: crash dump / stop. If you read this after it, it was contained.")
    w.log("DANGER %s: starting (last line reached before a crash)" % kind)
    _sync_log()
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=60)
        print("  returned: rc=%s" % r.returncode)
        print("  stdout: " + repr(r.stdout[-200:]))
        print("  stderr: " + repr(r.stderr[-300:]))
        w.log("DANGER %s: SURVIVED rc=%s" % (kind, r.returncode))
    except Exception as e:
        print("  exception: %r" % (e,))
        w.log("DANGER %s: exception %r" % (kind, e))


def _danger(kind):
    def f():
        test_danger(kind)
    f.__name__ = "danger_" + kind
    return f


def _print_results():
    print("")
    print("================================")
    print("  Ergebnis:")
    print("    OK:   " + str(_pass))
    print("    FAIL: " + str(_fail))
    if _errors:
        print("")
        print("  Fehler:")
        for item in _errors:
            print("  [ERR] " + item["name"] + ":")
            print("        " + item["msg"])
            if item["detail"]:
                print("        Detail: " + item["detail"])
            if item["hint"]:
                print("        Hinweis: " + item["hint"])
    print("================================")
    print("(A druecken um zurueck zum Menu)")
    wait_a()


def test_shell():
    """A small interactive shell: every line read with input() runs as subprocess.run(line, shell=True).
    All commands are native programs from {dev}:/python/bin/ (only cd, export and exit are the shell's own).
    Type 'exit' (or an empty line twice) to go back to the menu."""
    section("shell: input() -> subprocess.run(shell=True)")
    import os, subprocess
    print("Commands run as native programs in " + sys.prefix + "/bin (ls, cat, cp, rm -r, grep, ...).")
    print("cd / export work, 'exit' leaves, two empty lines leave too.")
    empty = 0
    while True:
        try:
            line = input(os.getcwd() + " $ ")
        except (EOFError, KeyboardInterrupt):
            break
        line = line.strip()
        if not line:
            empty += 1
            if empty >= 2:
                break
            continue
        empty = 0
        if line in ("exit", "quit"):
            break
        # Every line runs in its own `sh -c`, so cd and export (which change the shell's own state) are
        # done here: they would be lost with the child.
        if line == "cd" or line.startswith("cd "):
            arg = line[2:].strip() or os.environ.get("HOME", sys.prefix)
            try:
                os.chdir(arg)
            except OSError as e:
                print("cd: %s: %s" % (arg, e.strerror or e))
            continue
        if line.startswith("export "):
            for item in line[7:].split():
                k, eq, v = item.partition("=")
                if eq:
                    os.environ[k] = v
            continue
        try:
            p = subprocess.run(line, shell=True, stdin=subprocess.DEVNULL, capture_output=True, timeout=120)
        except Exception as e:
            print("shell error: " + repr(e))
            continue
        out = (p.stdout or b"").decode("utf-8", "replace")
        err = (p.stderr or b"").decode("utf-8", "replace")
        if out:
            print(out, end="" if out.endswith("\n") else "\n")
        if err:
            print(err, end="" if err.endswith("\n") else "\n")
        if p.returncode:
            print("[exit status %d]" % p.returncode)
    ok("shell", "left")


def test_ramzip():
    """Zip archives of .pyc served from RAM (Modules/ramzip.py): own zip built on the card, the
    explicit API, the number of SD accesses, and pip.zip (installed automatically at start-up)."""
    section("ramzip (zip import from RAM)")
    import traceback, os, sys, time, builtins, io, marshal

    def step(name, fn):
        print("  " + name + " ...")
        _sync_log()
        try:
            r = fn()
            ok(name, r if r is not None else "")
        except Exception as e:
            fail(name, e)
            print(traceback.format_exc())

    # opens of any file (open() and io.open_code) are recorded: the zip must be read ONCE
    opens = []
    _open, _open_code = builtins.open, io.open_code

    def spy_open(f, *a, **k):
        opens.append(str(f))
        return _open(f, *a, **k)

    def spy_open_code(p):
        opens.append(str(p))
        return _open_code(p)

    def zip_opens(path):
        return sum(1 for o in opens if o == path)

    work = sys.prefix + "/tmp/ramzip_t"
    zpath = work + "/rzlib.zip"
    state = {}

    def t_import():
        import ramzip
        state["rz"] = ramzip
        return "ramzip from " + str(getattr(ramzip, "__file__", "?"))

    def t_build():
        import zipfile, importlib._bootstrap_external as be, shutil
        try:
            shutil.rmtree(work)
        except OSError:
            pass
        os.makedirs(work)
        def pyc(src, name):
            return be._code_to_timestamp_pyc(compile(src, name, "exec"), 0, 0)
        with zipfile.ZipFile(zpath, "w", zipfile.ZIP_STORED) as z:
            z.writestr("rzlib/__init__.pyc", pyc("X = 42\ndef hi():\n    return 'hello from the zip'\n", "rzlib/__init__.py"))
            z.writestr("rzlib/sub.pyc", pyc("Y = 'sub'\n", "rzlib/sub.py"))
            for i in range(10):
                z.writestr("rzlib/m%d.pyc" % i, pyc("V = %d\n" % i, "rzlib/m%d.py" % i))
            z.writestr("rzlib/res/data.txt", "resource text\n")
            z.writestr("rzbad/__init__.pyc", b"\0\0\0\0" + b"\0" * 12)       # wrong magic number
        return "%d bytes" % os.path.getsize(zpath)

    def t_install():
        rz = state["rz"]
        assert rz.install(zpath) == zpath
        assert rz.install(zpath) == zpath                      # a second install does nothing
        assert zpath in rz.installed()
        mods = rz.modules(zpath)
        assert "rzlib" in mods and "rzlib.sub" in mods and "rzlib.m9" in mods, mods
        return "%d modules" % len(mods)

    def t_import_pkg():
        import rzlib, rzlib.sub
        assert rzlib.hi() == "hello from the zip" and rzlib.X == 42 and rzlib.sub.Y == "sub"
        assert rzlib.__file__ == zpath + "/rzlib/__init__.pyc", rzlib.__file__
        assert rzlib.__path__ == [zpath + "/rzlib"], rzlib.__path__
        assert rzlib.__spec__.loader.__class__.__name__ == "_Loader"
        return rzlib.__file__

    def t_sd_accesses():
        rz = state["rz"]
        rz.preload(zpath)                                      # the one big read
        builtins.open = spy_open
        io.open_code = spy_open_code
        try:
            import importlib
            n0 = len(opens)
            for i in range(10):
                importlib.import_module("rzlib.m%d" % i)
            assert zip_opens(zpath) == 0 and len(opens) == n0, opens[n0:]
        finally:
            builtins.open = _open
            io.open_code = _open_code
        return "10 imports, no file opened"

    def t_data():
        rz = state["rz"]
        assert rz.read(zpath, "rzlib/res/data.txt") == b"resource text\n"
        from importlib.resources import files
        assert files("rzlib").joinpath("res/data.txt").read_text() == "resource text\n"
        import rzlib
        assert rzlib.__spec__.loader.get_data(zpath + "/rzlib/res/data.txt") == b"resource text\n"
        try:
            rz.read(zpath, "rzlib/nothing")
            raise AssertionError("no error for a missing file")
        except FileNotFoundError:
            pass
        return "read(), importlib.resources, get_data()"

    def t_release():
        rz = state["rz"]
        rz.release(zpath)
        sys.modules.pop("rzlib.m0", None)
        builtins.open = spy_open
        try:
            n0 = len(opens)
            import rzlib.m0                                     # reads the archive again
            assert rzlib.m0.V == 0
            assert zip_opens(zpath) == 1, opens[n0:]
            sys.modules.pop("rzlib.m1", None)
            import rzlib.m1
            assert zip_opens(zpath) == 1, opens[n0:]            # and only once
        finally:
            builtins.open = _open
        return "re-read once after release()"

    def t_errors():
        rz = state["rz"]
        rz.install(zpath)
        for bad in (work + "/missing.zip",):
            try:
                rz.install(bad)
                raise AssertionError("install of a missing file worked")
            except OSError:
                pass
        junk = work + "/junk.zip"
        with open(junk, "wb") as f:
            f.write(b"this is not a zip file")
        try:
            rz.install(junk)
            raise AssertionError("install of a non-zip worked")
        except ValueError:
            pass
        try:
            import rzbad
            raise AssertionError("bad magic number accepted")
        except ImportError:
            pass
        try:
            rz.preload(work + "/never-installed.zip")
            raise AssertionError("preload of an unknown archive worked")
        except ValueError:
            pass
        return "missing file, non-zip, bad magic, unknown archive"

    def t_uninstall():
        rz = state["rz"]
        rz.uninstall(zpath)
        assert zpath not in rz.installed()
        try:
            rz.read(zpath, "rzlib/res/data.txt")
            raise AssertionError("read after uninstall worked")
        except ValueError:
            pass
        sys.modules.pop("rzlib.m5", None)
        try:
            import rzlib.m5            # the standard zipimport (path hook) may still find it, but not ramzip
            assert rzlib.m5.__spec__.loader.__class__.__name__ != "_Loader", "ramzip loader still used"
        except ImportError:
            pass
        import rzlib
        assert rzlib.hi() == "hello from the zip"                # already imported: stays
        return "importer gone, imported modules stay"

    def t_pip_zip():
        rz = state["rz"]
        pz = sys.prefix + "/lib/pip.zip"
        if not os.path.exists(pz):
            return "no " + pz + " (skipped)"
        assert pz in rz.installed(), rz.installed()
        h0 = w.heap_info()
        t0 = time.time()
        import pip
        assert pip.__file__.startswith(pz + "/"), pip.__file__
        builtins.open = spy_open
        io.open_code = spy_open_code
        try:
            n0 = len(opens)
            from pip._internal.cli.main import main
            import pip._internal.commands, pip._internal.network.session   # many modules
            assert zip_opens(pz) == 0, opens[n0:]
        finally:
            builtins.open = _open
            io.open_code = _open_code
        h1 = w.heap_info()
        return "pip %s from %s in %.1f s, heap +%.1f MB, no zip access" % (
            pip.__version__, pz, time.time() - t0, (h1[0] - h0[0]) / 1048576.0)

    def t_pip_certifi():
        pz = sys.prefix + "/lib/pip.zip"
        if not os.path.exists(pz):
            return "skipped"
        from importlib.resources import files
        data = files("pip._vendor.certifi").joinpath("cacert.pem").read_bytes()
        assert data.startswith(b"#") or b"BEGIN CERTIFICATE" in data[:4000]
        return "cacert.pem from the zip: %d bytes" % len(data)

    def t_pip_list():
        pz = sys.prefix + "/lib/pip.zip"
        if not os.path.exists(pz):
            return "skipped"
        t0 = time.time()
        rc = _pip_run(["list", "--disable-pip-version-check"])
        assert rc == 0, "pip list returned %r" % (rc,)
        return "pip list from the zip in %.1f s, heap used %.1f MB" % (
            time.time() - t0, w.heap_info()[0] / 1048576.0)

    step("import ramzip", t_import)
    step("build a zip of .pyc on the card", t_build)
    step("install()", t_install)
    step("import package + submodule", t_import_pkg)
    step("preload + imports without SD access", t_sd_accesses)
    step("read(), resources, get_data()", t_data)
    step("release() + one re-read", t_release)
    step("error cases", t_errors)
    step("uninstall()", t_uninstall)
    step("pip.zip: imports without SD access", t_pip_zip)
    step("pip.zip: certifi resource", t_pip_certifi)
    step("pip.zip: pip list", t_pip_list)
    try:
        import shutil
        shutil.rmtree(work)
    except Exception:
        pass


def _run_single(fn):
    global _pass, _fail, _errors
    _pass = 0
    _fail = 0
    _errors = []
    print("")
    print("================================")
    print("  " + fn.__name__)
    print("================================")
    w.log("RUN " + fn.__name__)
    fn()
    w.log("DONE " + fn.__name__)
    _print_results()


_trace_on = False


def toggle_trace():
    """Log EVERY Python function call to python-trace.log (very slow)."""
    global _trace_on
    import _wii_proc
    _trace_on = not _trace_on
    _wii_proc.trace(_trace_on)
    print("python call trace: " + ("ON (very slow, one SD write per call)" if _trace_on else "OFF"))


def run_all_tests():
    global _pass, _fail, _errors
    _pass = 0
    _fail = 0
    _errors = []
    print("")
    print("================================")
    print("  Alle Tests")
    print("================================")
    test_constants()
    test_video()
    test_filesystem()
    test_wpad()
    test_pad()
    test_conf()
    test_sys()
    test_audio()
    test_con()
    test_png()
    test_network()
    test_curl()
    test_curl_http()
    test_threading()
    _print_results()
    #test_frozen_modules()
    #test_builtin_modules()

# ======================================================= Modul-Tests (✅) ===

def _mok(m, info=""): ok(m, info)
def _mfail(m, e): fail(m, e)

def test_mod_array():
    section("array")
    try:
        import array
        a = array.array('i', [1, 2, 3])
        a.append(4)
        assert a[3] == 4 and len(a) == 4
        _mok("array", "len=" + str(len(a)))
    except Exception as e: _mfail("array", e)

def test_mod_binascii():
    section("binascii")
    try:
        import binascii
        h = binascii.hexlify(b"hello")
        assert h == b"68656c6c6f"
        assert binascii.unhexlify(h) == b"hello"
        b64 = binascii.b2a_base64(b"wii")
        assert binascii.a2b_base64(b64) == b"wii"
        _mok("binascii", repr(h))
    except Exception as e: _mfail("binascii", e)

def test_mod_bisect():
    section("_bisect")
    try:
        import _bisect
        a = [1, 3, 5, 7]
        assert _bisect.bisect_left(a, 4) == 2
        _bisect.insort_right(a, 4)
        assert a == [1, 3, 4, 5, 7]
        _mok("_bisect", str(a))
    except Exception as e: _mfail("_bisect", e)

def test_mod_bz2():
    section("_bz2")
    try:
        import _bz2
        data = b"hello wii " * 20
        comp = _bz2.BZ2Compressor()
        c = comp.compress(data) + comp.flush()
        dec = _bz2.BZ2Decompressor()
        assert dec.decompress(c) == data
        _mok("_bz2", str(len(data)) + "->" + str(len(c)) + "B")
    except Exception as e: _mfail("_bz2", e)

def test_mod_cmath():
    section("cmath")
    try:
        import cmath
        z = cmath.sqrt(-1)
        assert abs(z - 1j) < 1e-9
        _mok("cmath", "sqrt(-1)=" + str(z))
    except Exception as e: _mfail("cmath", e)

def test_mod_csv():
    section("_csv")
    try:
        import _csv, io
        buf = io.StringIO("a,b,c\n1,2,3\n")
        rows = list(_csv.reader(buf))
        assert rows == [["a","b","c"],["1","2","3"]]
        out = io.StringIO()
        _csv.writer(out).writerow(["x","y"])
        _mok("_csv", str(rows))
    except Exception as e: _mfail("_csv", e)

def test_mod_dbm():
    section("_dbm (ndbm)")
    try:
        import _dbm
        _mok("_dbm import", str(_dbm.open))
        path = "sd:/wiitest_dbm"
        try:
            db = _dbm.open(path, "n")
            db[b"key"] = b"val"
            assert db[b"key"] == b"val"
            db.close()
            _mok("_dbm open/write/read", "ok")
            import os
            try: os.remove(path + ".db")
            except: pass
        except OSError as e2:
            ok("_dbm file-op (SD ok?)", str(e2))
    except Exception as e: _mfail("_dbm", e)

def test_mod_elementtree():
    section("_elementtree")
    try:
        import _elementtree
        # SubElement benoetigt copy.py; nur Element direkt testen
        root = _elementtree.Element("root")
        root.set("val", "1")
        assert root.get("val") == "1"
        assert root.tag == "root"
        _mok("_elementtree", root.tag + " val=" + root.get("val"))
    except Exception as e: _mfail("_elementtree", e)

def test_mod_gdbm():
    section("_gdbm")
    try:
        import _gdbm
        _mok("_gdbm import", str(_gdbm.open))
        path = "sd:/wiitest_gdbm.db"
        try:
            db = _gdbm.open(path, "n")
            db["hello"] = "wii"
            assert db["hello"] == "wii"
            db.close()
            _mok("_gdbm open/write/read", "ok")
            import os
            try: os.remove(path)
            except: pass
        except Exception as e2:
            ok("_gdbm file-op", str(e2))
    except Exception as e: _mfail("_gdbm", e)

def test_mod_hashlib():
    section("hashlib (_md5/_sha2)")
    try:
        import _md5, _sha2
        h = _md5.md5(b"hello").hexdigest()
        assert len(h) == 32          # MD5 = 16 Bytes = 32 Hex-Zeichen
        h2 = _sha2.sha256(b"wii").hexdigest()
        assert len(h2) == 64         # SHA256 = 32 Bytes = 64 Hex-Zeichen
        _mok("hashlib", "md5=" + h[:8] + "... sha256ok")
    except Exception as e: _mfail("hashlib", e)

def test_mod_heapq():
    section("_heapq")
    try:
        import _heapq
        h = [5, 3, 1, 4, 2]
        _heapq.heapify(h)
        assert _heapq.heappop(h) == 1
        _heapq.heappush(h, 0)
        assert _heapq.heappop(h) == 0
        _mok("_heapq", str(h))
    except Exception as e: _mfail("_heapq", e)

def test_mod_hmac():
    section("_hmac")
    try:
        import _hmac
        # digestmod muss ein String-Name sein ("sha2_256" oder "sha256")
        h = _hmac.new(b"key", b"message", "sha2_256")
        dig = h.hexdigest()
        assert len(dig) == 64
        _mok("_hmac", dig[:16] + "...")
    except Exception as e: _mfail("_hmac", e)

def test_mod_json():
    section("_json")
    try:
        import _json
        # _json exposes encode_basestring and make_scanner/make_encoder
        s = _json.encode_basestring("hello \"wii\"")
        assert s == '"hello \\"wii\\""'
        _mok("_json", s)
    except Exception as e: _mfail("_json", e)

def test_mod_lsprof():
    section("_lsprof")
    try:
        import _lsprof
        prof = _lsprof.Profiler()
        prof.enable()
        x = sum(range(100))
        prof.disable()
        stats = prof.getstats()
        _mok("_lsprof", "entries=" + str(len(stats)) + " sum=" + str(x))
    except Exception as e: _mfail("_lsprof", e)

def test_mod_lzma():
    section("_lzma")
    try:
        import _lzma
        data = b"hello wii " * 5   # wenig Daten -> weniger RAM
        # FORMAT_ALONE=2, preset=0 braucht ~1MB statt >10MB
        comp = _lzma.LZMACompressor(format=_lzma.FORMAT_ALONE, preset=0)
        c = comp.compress(data) + comp.flush()
        dec = _lzma.LZMADecompressor(format=_lzma.FORMAT_ALONE)
        assert dec.decompress(c) == data
        _mok("_lzma", str(len(data)) + "->" + str(len(c)) + "B")
    except Exception as e: _mfail("_lzma", e)

def test_mod_md5():
    section("_md5")
    try:
        import _md5
        h = _md5.md5(b"hello").hexdigest()
        assert len(h) == 32
        h2 = _md5.md5(b"hello").digest()
        assert len(h2) == 16
        _mok("_md5", h)
    except Exception as e: _mfail("_md5", e)

def test_mod_pickle():
    section("_pickle")
    try:
        import _pickle, io
        data = {"wii": [1, 2, 3], "ok": True}
        buf = io.BytesIO()
        p = _pickle.Pickler(buf)
        p.dump(data)
        buf.seek(0)
        d = _pickle.Unpickler(buf).load()
        assert d == data
        _mok("_pickle", str(buf.tell()) + "B")
    except Exception as e: _mfail("_pickle", e)

def test_mod_pyexpat():
    section("pyexpat")
    try:
        import pyexpat
        p = pyexpat.ParserCreate()
        tags = []
        p.StartElementHandler = lambda name, _: tags.append(name)
        p.Parse("<root><a/><b/></root>", True)
        assert tags == ["root", "a", "b"]
        _mok("pyexpat", str(tags))
    except Exception as e: _mfail("pyexpat", e)

def test_mod_random():
    section("_random")
    try:
        import _random
        rng = _random.Random()
        r = int(rng.random() * 1000)
        rng.seed(42)
        v = rng.random()
        assert 0.0 <= v < 1.0
        _mok("_random", "val=" + str(round(v, 4)))
    except Exception as e: _mfail("_random", e)

def test_mod_sha1():
    section("_sha1")
    try:
        import _sha1
        h = _sha1.sha1(b"hello").hexdigest()
        assert len(h) == 40          # SHA1 = 20 Bytes = 40 Hex-Zeichen
        _mok("_sha1", h[:16] + "...")
    except Exception as e: _mfail("_sha1", e)

def test_mod_sha2():
    section("_sha2")
    try:
        import _sha2
        h256 = _sha2.sha256(b"hello").hexdigest()
        h512 = _sha2.sha512(b"hello").hexdigest()
        assert len(h256) == 64 and len(h512) == 128
        _mok("_sha2", h256[:16] + "...")
    except Exception as e: _mfail("_sha2", e)

def test_mod_sha3():
    section("_sha3")
    try:
        import _sha3
        h = _sha3.sha3_256(b"hello").hexdigest()
        assert len(h) == 64
        _mok("_sha3", h[:16] + "...")
    except Exception as e: _mfail("_sha3", e)

def test_mod_signal():
    section("_signal")
    try:
        import _signal   # C-Modul; signal.py-Wrapper nicht verfuegbar
        old = _signal.getsignal(_signal.SIGINT)
        _signal.signal(_signal.SIGINT, _signal.SIG_IGN)
        _signal.signal(_signal.SIGINT, old)
        _mok("_signal", "SIGINT=" + str(_signal.SIGINT))
    except Exception as e: _mfail("_signal", e)

def test_mod_socket():
    section("_socket")
    try:
        import _socket
        s = _socket.socket(_socket.AF_INET, _socket.SOCK_STREAM)
        s.close()
        _mok("_socket", "AF_INET=" + str(_socket.AF_INET))
        try:
            ip = _socket.gethostbyname("example.com")
            _mok("gethostbyname", ip)
        except Exception as e2:
            ok("gethostbyname (kein Netz ok)", str(e2))
    except Exception as e: _mfail("_socket", e)

def test_mod_ssl():
    section("_ssl")
    try:
        import _ssl
        b = _ssl.RAND_bytes(16)
        assert len(b) == 16
        _mok("_ssl", "RAND_bytes ok, ver=" + _ssl.OPENSSL_VERSION)
        ctx = _ssl._SSLContext(_ssl.PROTOCOL_TLS_CLIENT)
        ok("_SSLContext erstellt")
    except NotImplementedError:
        ok("_SSLContext wirft NotImplementedError (erwartet)")
    except Exception as e: _mfail("_ssl", e)

def test_mod_statistics():
    section("_statistics")
    try:
        import _statistics
        # _statistics exportiert nur _normal_dist_inv_cdf (C-Beschleuniger)
        # NormalDist ist in statistics.py (nicht verfuegbar auf Wii)
        fn = _statistics._normal_dist_inv_cdf
        v = fn(0.5, 0.0, 1.0)   # Median der Normalverteilung = 0
        assert abs(v) < 1e-6
        _mok("_statistics", "_normal_dist_inv_cdf(0.5)=" + str(round(v, 6)))
    except Exception as e: _mfail("_statistics", e)

def test_mod_struct():
    section("_struct")
    try:
        import _struct
        b = _struct.pack(">HI", 0xDEAD, 0xBEEFCAFE)
        h, i = _struct.unpack(">HI", b)
        assert h == 0xDEAD and i == 0xBEEFCAFE
        _mok("_struct", hex(h) + " " + hex(i))
    except Exception as e: _mfail("_struct", e)

def test_mod_symtable():
    section("_symtable")
    try:
        import _symtable   # C-Modul; symtable.py-Wrapper nicht verfuegbar
        t = _symtable.symtable("x = 1 + 2", "<test>", "exec")
        _mok("_symtable", str(t))
    except Exception as e: _mfail("_symtable", e)

def test_mod_unicodedata():
    section("unicodedata")
    try:
        import unicodedata
        name = unicodedata.name("A")
        assert name == "LATIN CAPITAL LETTER A"
        cat = unicodedata.category("A")
        _mok("unicodedata", name + " cat=" + cat)
    except Exception as e: _mfail("unicodedata", e)

def test_mod_uuid():
    section("_uuid")
    try:
        import _uuid
        # _uuid.generate_time_safe() gibt (bytes, int) zurueck
        result = _uuid.generate_time_safe()
        assert len(result[0]) == 16
        _mok("_uuid", repr(result[0].hex()))
    except Exception as e: _mfail("_uuid", e)

def test_mod_zlib():
    section("zlib")
    try:
        import zlib
        data = b"hello wii zlib " * 30
        c = zlib.compress(data)
        assert zlib.decompress(c) == data
        crc = zlib.crc32(data)
        _mok("zlib", str(len(data)) + "->" + str(len(c)) + "B crc=" + hex(crc))
    except Exception as e: _mfail("zlib", e)

def test_mod_zoneinfo():
    section("_zoneinfo")
    try:
        # datetime-Stub muss gesetzt sein (oben im File)
        import _zoneinfo
        _mok("_zoneinfo", "ZoneInfo=" + str(_zoneinfo.ZoneInfo))
    except Exception as e: _mfail("_zoneinfo", e)


MODULE_TESTS = [
    ("array",        test_mod_array),
    ("binascii",     test_mod_binascii),
    ("_bisect",      test_mod_bisect),
    ("_bz2",         test_mod_bz2),
    ("cmath",        test_mod_cmath),
    ("_csv",         test_mod_csv),
    ("_dbm",         test_mod_dbm),
    ("_elementtree", test_mod_elementtree),
    ("_gdbm",        test_mod_gdbm),
    ("hashlib",      test_mod_hashlib),
    ("_heapq",       test_mod_heapq),
    ("hmac/_hmac",   test_mod_hmac),
    ("_json",        test_mod_json),
    ("_lsprof",      test_mod_lsprof),
    ("_lzma",        test_mod_lzma),
    ("_md5",         test_mod_md5),
    ("_pickle",      test_mod_pickle),
    ("pyexpat",      test_mod_pyexpat),
    ("_random",      test_mod_random),
    ("_sha1",        test_mod_sha1),
    ("_sha2",        test_mod_sha2),
    ("_sha3",        test_mod_sha3),
    ("signal",       test_mod_signal),
    ("socket",       test_mod_socket),
    ("_ssl",         test_mod_ssl),
    ("_statistics",  test_mod_statistics),
    ("_struct",      test_mod_struct),
    ("symtable",     test_mod_symtable),
    ("unicodedata",  test_mod_unicodedata),
    ("_uuid",        test_mod_uuid),
    ("zlib",         test_mod_zlib),
    ("_zoneinfo",    test_mod_zoneinfo),
]


def run_all_module_tests():
    global _pass, _fail, _errors
    _pass = 0
    _fail = 0
    _errors = []
    print("")
    print("================================")
    print("  Alle Modul-Tests (" + str(len(MODULE_TESTS)) + ")")
    print("================================")
    for label, fn in MODULE_TESTS:
        try:
            fn()
        except Exception as e:
            fail(label, e)
    _print_results()


def show_narrow_menu(items, sel, hint="A=run  HOME=zurueck"):
    """Zeigt nur die Zeile darueber, die aktuelle (->), und die darunter."""
    n = len(items)
    above = ("    " + items[sel - 1][0]) if sel > 0     else ""
    curr  = " -> " + items[sel][0]
    below = ("    " + items[sel + 1][0]) if sel < n - 1 else ""
    print("")
    if above: print(above)
    print(curr)
    if below: print(below)
    print("  [" + str(sel + 1) + "/" + str(n) + "]  UP/DOWN  " + hint)


def module_test_menu():
    global _pass, _fail, _errors
    # Eintrag 0 = "Alle 32 testen", danach die einzelnen Module
    items = [(">> Alle 32 testen <<", run_all_module_tests)] + MODULE_TESTS
    sel = 0
    show_narrow_menu(items, sel)
    while True:
        w.update()
        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_HOME, 0):
            break
        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_UP, 0):
            sel = (sel - 1) % len(items)
            show_narrow_menu(items, sel)
        elif w.WPAD_ButtonsDown(w.WPAD_BUTTON_DOWN, 0):
            sel = (sel + 1) % len(items)
            show_narrow_menu(items, sel)
        elif w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0):
            label, fn = items[sel]
            if sel == 0:
                fn()   # run_all_module_tests hat eigene Ausgabe
            else:
                _run_single(fn)
            show_narrow_menu(items, sel)


# ----------------------------------------------------------------------- menu --
def snake():
  try:
    import snake
  except Exception as e:
    w.terminal_init()
    import io as _io
    _buf = _io.StringIO()
    _buf.write(type(e).__name__ + ": " + str(e) + "\n")
    _tb = e.__traceback__
    while _tb:
      _buf.write("  File " + str(_tb.tb_frame.f_code.co_filename)
                 + " line " + str(_tb.tb_lineno)
                 + " in " + str(_tb.tb_frame.f_code.co_name) + "\n")
      _tb = _tb.tb_next
    _msg = _buf.getvalue()
    try:
      with open("sd:/out.snake.txt", "a") as _f:
        _f.write(_msg)
    except Exception:
      pass
    raise
  finally:
    w.terminal_init()


# Hier neue Eintraege einfuegen: (Label, Funktion)
def _exists(p):
    try:
        f = open(p, "rb"); f.close(); return True
    except Exception:
        return False


def test_dlopen_so():
    """Laedt zur Laufzeit eine C-Extension (sd:/spam.so) via `import spam`.
    Voraussetzung: sd:/spam.so und sd:/symbols.map liegen auf sd:/."""
    import sys, _imp
    # kompakte Diagnose (kurze Zeilen, kein Umbruch auf schmalem Schirm)
    print("so-suffix: " + ("ja" if ".so" in _imp.extension_suffixes() else "NEIN"))
    # sind die externen Importer ueberhaupt installiert?
    print("meta_path: " + str(len(sys.meta_path)) +
          " hooks: " + str(len(sys.path_hooks)))
    print("spam.so: " + ("da" if _exists("sd:/spam.so") else "FEHLT"))
    # Findet der FileFinder sd:/ per listdir? (open() allein reicht ihm nicht)
    try:
        import os
        names = os.listdir("sd:/")
        print("ls sd:/: " + str(len(names)) + " eintr, spam.so " +
              ("DA" if "spam.so" in names else "NICHT"))
    except Exception as e:
        print("listdir ERR: " + repr(e)[:40])
    # Was liefert der Import-Finder direkt?
    try:
        import importlib.util as _iu
        sp = _iu.find_spec("spam")
        print("find_spec: " + (repr(sp)[:55] if sp else "None"))
    except Exception as e:
        print("find_spec ERR: " + repr(e)[:45])
    try:
        import spam
    except Exception as e:
        fail("import spam", e)
        return
    ok("import")
    try:
        ok("add(2,3)", spam.add(2, 3))
    except Exception as e:
        fail("add", e)
    try:
        ok("greet", spam.greet())
    except Exception as e:
        fail("greet", e)


def menu_dlopen_so():
    _run_single(test_dlopen_so)
    print("A = zurueck")
    wait_a()


def test_pip():
    print("=== pip test ===")

    # 0. Smoke-test re with \W before touching pip
    import re
    try:
        re.compile(r"\W+")
        print("re \\W+: OK")
        re.compile(r"[\w\W]")
        print("re [\\w\\W]: OK")
    except Exception as e:
        print("re compile error: " + repr(e))
        return

    # 1. import pip (from sd:/python/pip/ or sd:/hello/python/pip/)
    import os
    os.environ["NO_COLOR"] = "1"   # disable rich colour → skips ReprHighlighter regex
    import pip
    print("pip version: " + pip.__version__)

    # 2. show installed packages via importlib.metadata
    try:
        from importlib.metadata import packages_distributions
        pkgs = packages_distributions()
        print("installed packages (" + str(len(pkgs)) + "):")
        for name in sorted(pkgs)[:10]:
            print("  " + name + " -> " + str(pkgs[name]))
        if len(pkgs) > 10:
            print("  ... and " + str(len(pkgs) - 10) + " more")
    except Exception as e:
        print("importlib.metadata error: " + repr(e))
        _log_tb("importlib.metadata")

    # 3. pip list (dry-run, no network, no colour)
    import io, sys
    buf = io.StringIO()
    old_stdout = sys.stdout
    sys.stdout = buf
    try:
        from pip._internal.cli.main import main as pip_main
        pip_main(["list", "--no-index"])
    except SystemExit:
        pass
    except Exception as e:
        sys.stdout = old_stdout
        print("[pip list error] " + repr(e))
        _log_tb("pip list")
    finally:
        sys.stdout = old_stdout
    out = buf.getvalue().strip()
    if out:
        lines = out.splitlines()
        print("pip list output (" + str(len(lines)) + " lines):")
        for l in lines[:15]:
            print("  " + l)

    print("pip import: OK")


# ===================== pip (install / remove / test / list) ================
# Gemeinsame Konfiguration + Helfer fuer die vier pip-Menuepunkte.
# pypiserver: der PEP 503 Index liegt unter /simple/ (der Root gibt nur eine
# Willkommensseite zurueck).  --index-url MUSS auf /simple/ zeigen.
_PIP_INDEX   = "http://192.168.15.188:8080/simple/"   # PEP 503 simple index
_PIP_PKG     = "mein-testpaket"                        # PyPI-Name (dist-info)
_PIP_IMPORT  = "testpaket"                             # Import-Name (top_level.txt!)
# HTTP-Index ohne TLS -> pip braucht --trusted-host; Host aus der URL ableiten.
_PIP_TRUSTED = _PIP_INDEX.split("://", 1)[-1].split("/", 1)[0].split(":", 1)[0]


def _pip_target():
    """Installations-/Import-Ziel = aktiver Import-Pfad {dev}:/python/lib.
    Vom aktiven Device abgeleitet (sys.prefix == {dev}:/python)."""
    return sys.prefix + "/lib"


def _pip_run(args):
    """pip in-process ausfuehren; Ausgabe laeuft ueber den tee'd stdout."""
    try:
        from pip._internal.cli.main import main as pip_main
        return pip_main(args)
    except SystemExit as e:
        return e.code
    except Exception as e:
        print("  pip error: " + repr(e))
        _log_tb("pip " + " ".join(str(a) for a in args))
        return None


def _pip_tempdir():
    """Schreibbares tempdir sicherstellen (TMPDIR von Py_Init_Custom)."""
    import os, tempfile
    _TMP = os.environ.get("TMPDIR") or (sys.prefix + "/tmp")
    try:
        os.mkdir(_TMP)
    except OSError:
        pass
    tempfile.tempdir = _TMP
    os.environ["TMPDIR"] = _TMP
    return _TMP


def test_pip_install():
    section("pip install (lokaler Index)")
    import os, re
    if not w.IsNetReady():
        fail("pip install (Netz nicht bereit)", "IsNetReady()==0")
        return
    os.environ["NO_COLOR"] = "1"       # kein ANSI-Muell im Terminal/Log
    _pip_tempdir()
    TARGET = _pip_target()

    # 1. Was ist installierbar? -> /simple/ abrufen und Paket-Links parsen
    print("1) Index abfragen: " + _PIP_INDEX)
    try:
        r = w.curl_get(_PIP_INDEX, timeout_ms=15000, verify_peer=0, verify_host=0)
        body = r.get("body", b"")
        if isinstance(body, (bytes, bytearray)):
            body = bytes(body).decode("utf-8", "replace")
        pkgs = re.findall(r'<a[^>]*>([^<]+)</a>', body)
        print("   verfuegbar (" + str(len(pkgs)) + "): "
              + ", ".join(p.strip() for p in pkgs[:10]))
    except Exception as e:
        print("   index error: " + repr(e))
        _log_tb("index-get")

    # 2. Installieren (wheel-only: keine Build-Isolation/subprocess auf Wii)
    print("2) install " + _PIP_PKG + " -> " + TARGET)
    rc = _pip_run([
        "install",
        "--index-url", _PIP_INDEX,
        "--trusted-host", _PIP_TRUSTED,
        "--target", TARGET,
        "--no-cache-dir", "--no-build-isolation", "--no-deps",
        "--disable-pip-version-check", "--no-input", "-v",
        _PIP_PKG,
    ])
    print("   rc=" + str(rc))
    if rc == 0:
        ok("pip install " + _PIP_PKG)
    else:
        fail("pip install " + _PIP_PKG, "rc=" + str(rc))


def test_pip_list():
    section("pip list (installiert unter {dev}:/python/lib)")
    try:
        import importlib.metadata as md
    except Exception as e:
        _log_tb("import importlib.metadata")
        return fail("import importlib.metadata", e)
    import importlib
    TARGET = _pip_target()
    importlib.invalidate_caches()
    found = 0
    try:
        for d in md.distributions(path=[TARGET]):
            try:
                nm = d.metadata["Name"]
            except Exception:
                nm = "?"
            print("  - " + str(nm) + " " + str(d.version))
            found += 1
    except Exception as e:
        print("  metadata error: " + repr(e))
        _log_tb("pip-list")
    if found == 0:
        print("  (keine Pakete installiert)")
    ok("pip list", str(found) + " Distributionen")


def test_pip_import():
    section("pip test: import " + _PIP_IMPORT + " + .hallo()")
    import importlib
    TARGET = _pip_target()
    try:
        if TARGET not in sys.path:
            sys.path.insert(0, TARGET)
        importlib.invalidate_caches()
        sys.modules.pop(_PIP_IMPORT, None)
        mod = importlib.import_module(_PIP_IMPORT)
        result = mod.hallo()
        print("  " + _PIP_IMPORT + ".hallo() = " + repr(result))
        ok(_PIP_IMPORT + ".hallo()", result)
    except Exception as e:
        print("  import/test error: " + repr(e))
        fail(_PIP_IMPORT + " import", e)
        _log_tb("import-" + _PIP_IMPORT)


def test_pip_remove():
    # pip uninstall kennt --target nicht -> Paket-Ordner + dist-info manuell weg.
    section("pip remove " + _PIP_PKG)
    import os, shutil, glob
    TARGET = _pip_target()
    sys.modules.pop(_PIP_IMPORT, None)
    removed = []
    for cand in (TARGET + "/" + _PIP_IMPORT, TARGET + "/" + _PIP_IMPORT + ".py"):
        if os.path.isdir(cand):
            shutil.rmtree(cand, ignore_errors=True)
            removed.append(cand)
        elif os.path.isfile(cand):
            os.remove(cand)
            removed.append(cand)
    for meta in glob.glob(TARGET + "/" + _PIP_IMPORT + "*-info") + \
                glob.glob(TARGET + "/" + _PIP_PKG.replace("-", "_") + "*-info"):
        shutil.rmtree(meta, ignore_errors=True)
        removed.append(meta)
    for rmd in removed:
        print("  entfernt: " + rmd)
    if removed:
        ok("pip remove " + _PIP_PKG, str(len(removed)) + " Eintraege")
    else:
        print("  (nichts zu entfernen gefunden)")


def test_pathfinder():
    section("PathFinder/FileFinder Diagnose")
    # Prueft, ob der originale FileFinder den aktiven Import-Pfad scannen kann.
    import os
    P = (sys.path[0] if sys.path else sys.prefix + "/lib")   # {dev}:/python/lib

    print("1) sys.path[:6] = " + repr(sys.path[:6]))

    try:
        _hooks = [getattr(h, "__name__", type(h).__name__) for h in sys.path_hooks]
        print("2) sys.path_hooks = " + repr(_hooks))
    except Exception as e:
        print("2) path_hooks FAIL: " + repr(e))

    try:
        st = os.stat(P)
        print("3) os.stat(sd:/python): mode=0o%o mtime=%r" % (st.st_mode, st.st_mtime))
        print("   os.path.isdir = " + str(os.path.isdir(P)))
    except Exception as e:
        print("3) os.stat FAIL: " + repr(e))
        _log_tb("stat")

    try:
        entries = os.listdir(P)
        print("4) os.listdir count = " + str(len(entries)))
        print("   'linecache.py' drin: " + str("linecache.py" in entries))
        print("   erste 8: " + repr(sorted(entries)[:8]))
    except Exception as e:
        print("4) os.listdir FAIL: " + repr(e))
        _log_tb("listdir")

    # direkter FileFinder-Test (umgeht WiiSourceFinder)
    try:
        import importlib.machinery as m
        ff = m.FileFinder(
            P,
            (m.SourceFileLoader, m.SOURCE_SUFFIXES),
            (m.ExtensionFileLoader, m.EXTENSION_SUFFIXES),
        )
        print("5) FileFinder('linecache') = " + repr(ff.find_spec("linecache")))
        print("   FileFinder('_bisect')  = " + repr(ff.find_spec("_bisect")))
    except Exception as e:
        print("5) FileFinder FAIL: " + repr(e))
        _log_tb("filefinder")

    # path_hook direkt: akzeptiert ein Hook sd:/python?
    try:
        for h in sys.path_hooks:
            _nm = getattr(h, "__name__", type(h).__name__)
            try:
                print("6) path_hook " + _nm + " -> " + repr(h(P)))
            except Exception as e2:
                print("6) path_hook " + _nm + " rejected: " + repr(e2))
    except Exception as e:
        print("6) path_hook loop FAIL: " + repr(e))

    print("pathfinder diag: fertig")


def test_input():
    section("input() / sys.stdin (WiiStdin)")

    # 1. Pruefen ob sys.stdin korrekt gesetzt ist
    try:
        import sys
        t = type(sys.stdin).__name__
        ok("sys.stdin type", t)
        ok("sys.stdin.readable()", sys.stdin.readable())
    except Exception as e:
        fail("sys.stdin", e)

    # 2. input() mit Prompt — Benutzer gibt Text ein
    print("")
    print("Bitte einen Text eingeben (Wiimote oder USB-Tastatur):")
    try:
        entered = input(">> ")
        ok("input() zurueckgegeben", repr(entered))
        ok("input() ist str", isinstance(entered, str))
        ok("input() Laenge", len(entered))
    except Exception as e:
        fail("input()", e)
        return

    # 3. Nochmal mit leerem Enter — leere Eingabe testen
    print("Nochmal Enter druecken ohne Eingabe (Leerzeile):")
    try:
        empty = input("")
        ok("leere Eingabe", repr(empty))
    except Exception as e:
        fail("leere Eingabe", e)

    # 4. sys.stdin.readline() direkt
    print("sys.stdin.readline() direkt (einen Satz eingeben):")
    try:
        import sys
        line = sys.stdin.readline()
        ok("sys.stdin.readline()", repr(line))
        ok("endet mit \\n", line.endswith("\n"))
    except Exception as e:
        fail("sys.stdin.readline()", e)


def test_terminal_ctrl():
    section("Terminal-Steuerzeichen & ANSI")
    import time, sys

    def _pause(msg="A druecken"):
        print("  [" + msg + "]")
        wait_a(3000)

    # --- 1. \r: gleiche Zeile ueberschreiben ---
    print("=== \\r: Zahl zaehlt hoch in EINER Zeile ===")
    for i in range(11):
        print(f"\rFortschritt: {i}/10  ", end="", flush=True)
        time.sleep(0.3)
    print("")
    ok("\\r Zeilenueberschreiben")
    _pause()

    # --- 2. \b: Backspace ---
    print("=== \\b: soll nur 'XYZ' zeigen (nicht 'ABCXYZ') ===")
    sys.stdout.write("ABC\b\b\bXYZ\n")
    sys.stdout.flush()
    ok("\\b Backspace")
    _pause()

    # --- 3. \t: Tabulator ---
    print("=== \\t: Spalten ausgerichtet ===")
    print("A\tB\tC")
    print("Lang\tKurz\tX")
    print("12345678\t2\t3")
    ok("\\t Tabulator")
    _pause()

    # --- 4. \v / \a ---
    sys.stdout.write("vor-\\v\vnach-\\v\n")
    sys.stdout.flush()
    sys.stdout.write("\a")   # Bell ignorieren
    sys.stdout.flush()
    ok("\\v und \\a (kein Crash)")

    # --- 5. ANSI-Farben 30-37 (je eine Zeile) ---
    print("=== ANSI-Farben 30-37 ===")
    farben = [
        (30, "30 Schwarz"), (31, "31 Rot"),     (32, "32 Gruen"),  (33, "33 Gelb"),
        (34, "34 Blau"),    (35, "35 Magenta"), (36, "36 Cyan"),   (37, "37 Grau"),
    ]
    for code, name in farben:
        print(f"\033[{code}m{name}\033[0m")
    ok("ANSI 30-37 (jede Zeile = andere Farbe?)")
    _pause()

    # --- 6. ANSI-Hellfarben 90-97 ---
    print("=== ANSI-Hellfarben 90-97 ===")
    for code, name in farben:
        print(f"\033[{code + 60}m{code + 60} {name[3:]}\033[0m")
    ok("ANSI 90-97 (helle Varianten)")
    _pause()

    # --- 7. Bold ---
    print("=== Bold ===")
    print("Normal | \033[1mFett\033[0m | \033[1;31mFett+Rot\033[0m | \033[1;32mFett+Gruen\033[0m")
    ok("\\033[1m Bold")
    _pause()

    # --- 8. Fortschrittsbalken ---
    print("=== Fortschrittsbalken (\\r + Farbe) ===")
    total = 30
    for i in range(total + 1):
        filled = i * 20 // total
        bar = "\033[32m" + "#" * filled + "\033[0m" + "-" * (20 - filled)
        print(f"\r[{bar}] {i * 100 // total:3d}%", end="", flush=True)
        time.sleep(0.05)
    print("")
    ok("Fortschrittsbalken")
    _pause()

    # --- 9. \033[K Zeile loeschen ---
    print("=== \\033[K: nur 'XXX' soll sichtbar bleiben ===")
    sys.stdout.write("AAAABBBBCCCC\r\033[KXXX\n")
    sys.stdout.flush()
    ok("\\033[K Zeile loeschen")
    _pause()

    # --- 10. \033[2J Bildschirm loeschen ---
    print("=== \\033[2J: Bildschirm KOMPLETT loeschen ===")
    print("In 2 Sekunden sollte alles schwarz werden...")
    time.sleep(2.0)
    sys.stdout.write("\033[2J")
    sys.stdout.flush()
    # kurz schwarz lassen, dann OK melden
    time.sleep(1.0)
    ok("\\033[2J Bildschirm geloescht")
    _pause("War der Schirm kurz schwarz? A=ja")

    print("Terminal-Test fertig.")

def test_module_all():
    try:
        import runpy
        runpy.run_module("test_all", run_name="__main2__")
    except:
        return fail("test_all", sys.exc_info()[1])


def test_sockets_diag():
    """Diagnose: blocking vs. non-blocking connect auf dem aktiven libogc-Netz-
    stack.  Isoliert das 'EINPROGRESS (119)'-Problem (errno 119 == EINPROGRESS
    auf newlib; strerror-Text 'Connection already in progress' ist irrefuehrend)
    von pip/urllib3.  Es geht zum SELBEN Server wie 'pip install'
    (aus _PIP_INDEX abgeleitet).

    Jeder Teilschritt wird sofort via _sync_log() auf die physische SD
    committet, damit die Diagnose auch bei einem harten Absturz (DSI, keine
    Python-Exception) im python-log-crash.log nachlesbar ist."""
    section("Socket-Diagnose (blocking vs. non-blocking connect)")
    import socket, errno
    import select as _sel

    # Host/Port aus der pip-Index-URL ableiten -> exakt derselbe Server wie pip
    _netloc = _PIP_INDEX.split("://", 1)[-1].split("/", 1)[0]
    if ":" in _netloc:
        HOST, _p = _netloc.split(":", 1)
        try:
            PORT = int(_p)
        except ValueError:
            PORT = 80
    else:
        HOST, PORT = _netloc, 80
    print("Ziel: " + HOST + ":" + str(PORT)
          + "   (EINPROGRESS == errno " + str(errno.EINPROGRESS) + ")")

    if not w.IsNetReady():
        fail("socket-diag (Netz nicht bereit)", "IsNetReady()==0")
        _sync_log()
        return

    req = ("GET /simple/ HTTP/1.0\r\nHost: " + HOST + "\r\n\r\n").encode()

    def _errinfo(e):
        return ("errno=" + str(e.errno) + " ("
                + str(errno.errorcode.get(e.errno, "?")) + ")")

    # --- Test 1: BLOCKING connect (timeout None) -> umgeht non-blocking-Pfad --
    print("")
    print("=== Test 1: blocking connect (settimeout(None)) ===")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.settimeout(None)
        s.connect((HOST, PORT))
        ok("T1 connect")
        s.sendall(req)
        ok("T1 sendall", str(len(req)) + "B")
        data = s.recv(64)
        ok("T1 recv", repr(data[:40]))
    except OSError as e:
        fail("T1", e, _errinfo(e))
    finally:
        try: s.close()
        except Exception: pass
    _sync_log()   # Diagnose sofort auf SD sichern

    # --- Test 2: connect MIT timeout -> der Pfad den pip/urllib3 nimmt --------
    print("")
    print("=== Test 2: connect mit settimeout(10) ===")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.settimeout(10)
        s.connect((HOST, PORT))
        ok("T2 connect")
        so_err = s.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
        ok("T2 SO_ERROR direkt nach connect", so_err)
        s.sendall(req)
        ok("T2 sendall", str(len(req)) + "B")
        data = s.recv(64)
        ok("T2 recv", repr(data[:40]))
    except OSError as e:
        fail("T2", e, _errinfo(e))
    finally:
        try: s.close()
        except Exception: pass
    _sync_log()

    # --- Test 3: explizit NON-blocking connect + manuelles select ------------
    #     Baut exakt den Pfad nach, den CPython intern im timeout-Fall geht:
    #     connect_ex -> EINPROGRESS -> select(writable) -> getsockopt(SO_ERROR).
    #     Zeigt, ob select zu frueh 'writable' meldet oder SO_ERROR luegt.
    print("")
    print("=== Test 3: non-blocking connect + select ===")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.setblocking(False)
        rc = s.connect_ex((HOST, PORT))
        print("  connect_ex rc=" + str(rc) + " ("
              + str(errno.errorcode.get(rc, "?")) + ")   "
              + "(EINPROGRESS hier = NORMAL)")
        r, wli, x = _sel.select([s], [s], [s], 10)
        print("  select: readable=" + str(bool(r))
              + " writable=" + str(bool(wli)) + " exc=" + str(bool(x)))
        so_err = s.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
        ok("T3 SO_ERROR nach select", str(so_err) + " ("
           + str(errno.errorcode.get(so_err, "?")) + ")")
        if so_err == 0:
            s.setblocking(True)
            s.sendall(req)
            ok("T3 sendall", str(len(req)) + "B")
            data = s.recv(64)
            ok("T3 recv", repr(data[:40]))
        else:
            fail("T3 connect unvollstaendig",
                 "SO_ERROR=" + str(so_err))
    except OSError as e:
        fail("T3", e, _errinfo(e))
    finally:
        try: s.close()
        except Exception: pass
    _sync_log()

    # --- Test 4: select()-Varianten auf einem SAUBER verbundenen Socket ------
    #     Isoliert, WELCHE fd-Menge net_select ablehnt (read/write/except).
    #     Ein verbundener Socket ist sofort writable -> 2s Timeout genuegt.
    #     Verdacht: libogc2s net_select lehnt exceptset (..E) ab.
    print("")
    print("=== Test 4: select-Varianten (verbundener Socket) ===")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.settimeout(10)
        s.connect((HOST, PORT))
        fd = s.fileno()
        print("  fileno = " + str(fd))
        s.setblocking(True)
        variants = [
            ("R..", [s], [],  []),
            (".W.", [],  [s], []),
            ("..E", [],  [],  [s]),
            ("RW.", [s], [s], []),
            ("RWE", [s], [s], [s]),
        ]
        for name, rl, wl, xl in variants:
            try:
                r, wr, x = _sel.select(rl, wl, xl, 2)
                ok("T4 select " + name,
                   "r=" + str(len(r)) + " w=" + str(len(wr)) + " x=" + str(len(x)))
            except OSError as e:
                fail("T4 select " + name, e, _errinfo(e))
            _sync_log()
    except OSError as e:
        fail("T4 setup", e, _errinfo(e))
    finally:
        try: s.close()
        except Exception: pass
    _sync_log()

    # --- Test 5: socket.create_connection -> genau das nutzt urllib3/pip ------
    print("")
    print("=== Test 5: socket.create_connection((host,port), 10) ===")
    s = None
    try:
        s = socket.create_connection((HOST, PORT), timeout=10)
        ok("T5 create_connection", "fileno=" + str(s.fileno()))
        s.sendall(req)
        ok("T5 sendall", str(len(req)) + "B")
        data = s.recv(64)
        ok("T5 recv", repr(data[:40]))
    except OSError as e:
        fail("T5", e, _errinfo(e))
    finally:
        try:
            if s is not None: s.close()
        except Exception: pass
    _sync_log()

    # --- Test 6: http.client -> stdlib-HTTP (naeher an pip/urllib3) -----------
    print("")
    print("=== Test 6: http.client HTTPConnection GET /simple/ ===")
    try:
        import http.client
        conn = http.client.HTTPConnection(HOST, PORT, timeout=10)
        conn.request("GET", "/simple/")
        resp = conn.getresponse()
        ok("T6 status", str(resp.status) + " " + str(resp.reason))
        body = resp.read(80)
        ok("T6 body", repr(body[:50]))
        conn.close()
    except Exception as e:
        fail("T6", e, _errinfo(e) if isinstance(e, OSError) else "")
        _log_tb("T6 http.client")
    _sync_log()

    # --- Test 7/8: recv_into mit grossem vs. mittlerem Buffer -----------------
    #     Gleicher (funktionierender) HTTP/1.0-Send wie T5, nur die recv-Methode
    #     variiert: isoliert, ob net_recv() mit grossem Buffer (IOS-IPC-Limit?)
    #     haengt. T6 nutzt recv_into(bytearray(65537)) via http.client.
    for _tag, _bufsz in (("T7 recv_into 65537B", 65537), ("T8 recv_into 4096B", 4096)):
        print("")
        print("=== " + _tag + " ===")
        s = None
        try:
            s = socket.create_connection((HOST, PORT), timeout=10)
            s.sendall(req)                      # identisch zu T5 (funktioniert)
            buf = bytearray(_bufsz)
            n = s.recv_into(buf)
            ok(_tag, str(n) + "B: " + repr(bytes(buf[:40])))
        except OSError as e:
            fail(_tag, e, _errinfo(e))
        finally:
            try:
                if s is not None: s.close()
            except Exception: pass
        _sync_log()

    print("")
    print("Socket-Diagnose fertig.")


def test_socketpair_diag():
    """Verifiziert socket.socketpair() + asyncio.new_event_loop().
    Die Wii-Emulation (wii_socket_stubs.c) baut einen echten TCP-Loopback
    (bind explicit port -> listen -> connect device-IP -> accept), weil
    IOS/libogc net_bind port 0 mit EINVAL ablehnt."""
    section("socketpair / asyncio self-pipe")
    import socket, errno
    def _ei(e):
        return ("errno=" + str(e.errno) + " ("
                + str(errno.errorcode.get(e.errno, "?")) + ")")

    # 1) socketpair erstellen (asyncio self-pipe nutzt genau das)
    a = b = None
    try:
        a, b = socket.socketpair()
        ok("socketpair erstellt", "fds=" + str(a.fileno()) + "," + str(b.fileno()))
        # 2) bidirektionales I/O ueber das pair -> echter Loopback-Beweis
        a.sendall(b"ping")
        got = b.recv(16)
        ok("socketpair a->b", repr(got))
        b.sendall(b"pong")
        got2 = a.recv(16)
        ok("socketpair b->a", repr(got2))
    except OSError as e:
        fail("socketpair", e, _ei(e))
    finally:
        for _s in (a, b):
            try:
                if _s is not None: _s.close()
            except Exception: pass
    _sync_log()

    # 3) asyncio event loop (scheiterte frueher an socketpair -> OSError(22))
    try:
        import asyncio
        loop = asyncio.new_event_loop()
        ok("asyncio.new_event_loop", type(loop).__name__)
        try:
            loop.call_soon(lambda: None)
            loop.stop()
            loop.run_forever()
            ok("asyncio loop run/stop")
        finally:
            loop.close()
    except Exception as e:
        fail("asyncio.new_event_loop", e,
             _ei(e) if isinstance(e, OSError) else "")
        _log_tb("asyncio")
    _sync_log()

    print("")
    print("socketpair/asyncio fertig.")


MENU = [
    ("Alle Tests",    run_all_tests),
    ("dlopen .so",    menu_dlopen_so),
    ("constants",     lambda: _run_single(test_constants)),
    ("video",         lambda: _run_single(test_video)),
    ("filesystem",    lambda: _run_single(test_filesystem)),
    ("wpad",          lambda: _run_single(test_wpad)),
    ("pad",           lambda: _run_single(test_pad)),
    ("pad sampling",  lambda: _run_single(test_pad_sampling)),
    ("sys power/reset", lambda: _run_single(test_sys_power_reset)),
    ("conf",          lambda: _run_single(test_conf)),
    ("sys info",      lambda: _run_single(test_sys)),
    ("audio (dma)",   lambda: _run_single(test_audio)),
    ("audio play",    lambda: _run_single(test_audio_play)),
    ("graphics",      lambda: _run_single(test_graphics)),
    ("con",           lambda: _run_single(test_con)),
    ("net api",       lambda: _run_single(test_netapi)),
    ("socket diag",   lambda: _run_single(test_sockets_diag)),
    ("socketpair diag", lambda: _run_single(test_socketpair_diag)),
    ("png",           lambda: _run_single(test_png)),
    ("network",       lambda: _run_single(test_network)),
    ("curl (https)",  lambda: _run_single(test_curl)),
    ("curl (http)",   lambda: _run_single(test_curl_http)),
    ("threading",     lambda: _run_single(test_threading)),
    ("interpreters",  lambda: _run_single(test_interpreters)),
    ("subprocess",    lambda: _run_single(test_subprocess)),
    ("kill children", lambda: _run_single(test_kill)),
    ("os.kill/waitpid/spawn", lambda: _run_single(test_os_proc)),
    ("os.fork (real)", lambda: _run_single(test_fork)),
    ("os.fork Diagnose", lambda: _run_single(test_fork_diag)),
    ("os.pipe", lambda: _run_single(test_pipe)),
    ("os extras (_wii_osext)", lambda: _run_single(test_osext)),
    ("ramzip (zip import from RAM)", lambda: _run_single(test_ramzip)),
    ("MMU address spaces", lambda: _run_single(test_mmu)),
    ("paths (sd:/ drives)", lambda: _run_single(test_paths)),
    ("stress (hostile children)", lambda: _run_single(test_stress)),
    ("DANGER: py child eats all memory", lambda: _run_single(_danger("heap"))),
    ("DANGER: py child C stack overflow", lambda: _run_single(_danger("cstack"))),
    ("DANGER: py child ctypes NULL read", lambda: _run_single(_danger("ctypes"))),
    ("DANGER: ELF child NULL write", lambda: _run_single(_danger("segv"))),
    ("DANGER: ELF child stack overflow", lambda: _run_single(_danger("stack"))),
    ("DANGER: ELF child illegal instruction", lambda: _run_single(_danger("illegal"))),
    ("trace calls on/off", toggle_trace),
    ("write sd",      lambda: _run_single(test_write_sd)),
    ("write usb",     lambda: _run_single(test_write_usb)),
    ("terminal ctrl",  lambda: _run_single(test_terminal_ctrl)),
    ("input()",        lambda: _run_single(test_input)),
    ("shell (input -> shell=True)", lambda: _run_single(test_shell)),
    ("pip",            lambda: _run_single(test_pip)),
    ("pip install",    lambda: _run_single(test_pip_install)),
    ("pip remove",     lambda: _run_single(test_pip_remove)),
    ("pip test",       lambda: _run_single(test_pip_import)),
    ("pip list",       lambda: _run_single(test_pip_list)),
    ("pathfinder diag", lambda: _run_single(test_pathfinder)),
    ("frozen modules", lambda: _run_single(test_frozen_modules)),
    ("builtin modules", lambda: _run_single(test_builtin_modules)),
    ("module tests",   module_test_menu),
    ("module test all", lambda: _run_single(test_module_all)),
    ("snake",          snake),

    # ("mein Test",   my_test_fn),
]


def show_menu(sel):
    show_narrow_menu(MENU, sel, "A=run  HOME=beenden")


def menu_loop():
    sel = 0
    show_menu(sel)
    while True:
        w.update()

        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_HOME, 0):
            print("Beende.")
            break

        if w.WPAD_ButtonsDown(w.WPAD_BUTTON_UP, 0):
            sel = (sel - 1) % len(MENU)
            show_menu(sel)

        elif w.WPAD_ButtonsDown(w.WPAD_BUTTON_DOWN, 0):
            sel = (sel + 1) % len(MENU)
            show_menu(sel)

        elif w.WPAD_ButtonsDown(w.WPAD_BUTTON_A, 0):
            label, fn = MENU[sel]
            print("")
            print("> " + label)
            try:
                fn()
            except Exception as e:
                t, v, _tb = sys.exc_info()
                print("[CRASH] " + repr(e))
                print("  type: " + str(t))
                print("  str:  " + str(v))
                print("(A druecken um weiter)")
                wait_a()
            _sync_log()   # commit this run's output to the physical SD card
            show_menu(sel)


# -------------------------------------------------------------------------- start

print("test.py gestartet")
menu_loop()
print("test.py fertig")
