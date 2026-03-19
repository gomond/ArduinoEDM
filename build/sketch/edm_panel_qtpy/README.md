#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_panel_qtpy\\README.md"
# EDM Panel — QtPy Implementation

Cross-platform EDM control panel UI built with **PySide6** and **Qt Designer**, providing a native Python alternative to the LVGL implementation.

## Runtime Requirement

- **Python 3.12 only**
- Python 3.13 is currently not supported for this panel build
- Use `run.py` or `run_clean.py` with a Python 3.12 interpreter

## Features

- **5 tabbed screens**: Run, Setup, Alarms, Service
- **Serial communication**: Real-time telemetry from ArduinoEDM firmware
- **Dark theme**: Matching LVGL design (dark blue + cyan accents)
- **Touch-friendly**: Large buttons (≥56px) and intuitive layout
- **Qt Designer compatible**: Edit `.ui` files in visual designer
- **Cross-platform**: Windows, macOS, Linux

## Quick Start

### 1. Install dependencies

```bash
python3.12 -m venv .venv
# Windows PowerShell
.venv\Scripts\Activate.ps1

pip install -r requirements.txt
```

If `python` points to a different interpreter on your machine, invoke Python 3.12 explicitly, for example:

```bash
py -3.12 -m pip install -r requirements.txt
```

### 2. Run the application

```bash
python run.py [SERIAL_PORT]
```

Examples:
```bash
# Windows (auto-detect or specify)
py -3.12 run.py COM3

# macOS
python3.12 run.py /dev/tty.usbserial-14130

# Linux
python3.12 run.py /dev/ttyUSB0
```

If no port is specified, the app attempts to connect to `COM3` (Windows) or `/dev/ttyUSB0` (Linux).

## Project Structure

```
edm_panel_qtpy/
├── requirements.txt          # Python dependencies
├── README.md                # This file
│
├── ui/                      # Qt Designer .ui files (loaded at runtime by QUiLoader)
│   ├── run_screen.ui        # Run/operation screen
│   ├── setup_screen.ui      # Configuration screen
│   ├── alarms_screen.ui     # Event log and alarms
│   └── service_screen.ui    # Manual commands + device info
│
├── src/                     # Python source code
│   ├── app_v2_fixed.py     # Canonical application window
│   ├── app.py              # Compatibility wrapper -> app_v2_fixed
│   ├── app_v2.py           # Compatibility wrapper -> app_v2_fixed
│   ├── edm_serial.py       # Serial protocol handler
│   └── theme.py            # Colors and stylesheet
│
└── resources/               # Icons, images, etc. (optional)
```

## Qt Designer Workflow

### Opening .ui files in Designer

1. **Install Qt 6** (if you haven't already):
   - Download from [qt.io](https://qt.io) or install via your package manager
   - On Windows: Use the Qt installed with PySide6

2. **Open a .ui file**:
   ```bash
   # Windows
   "C:\Qt\6.x\bin\designer.exe" ui/run_screen.ui

   # macOS (if installed via Homebrew)
   designer ui/run_screen.ui

   # Linux (if installed)
   designer ui/run_screen.ui
   ```

   Or use PySide6's integrated designer:
   ```bash
   pyside6-designer ui/run_screen.ui
   ```

3. **Edit the UI visually**:
   - Drag widgets from the left panel
   - Set properties on the right
   - Arrange in the canvas
   - Connect signals to slots (optional)

4. **Save the .ui file** (Ctrl+S)

5. **Relaunch the app** to see your changes (no build step needed — `QUiLoader` reads the `.ui` file directly at runtime):
   ```bash
   py -3.12 run.py [PORT]
   ```

### Example: Adding a new control to Run screen

1. Open `ui/run_screen.ui` in Qt Designer
2. Drag a `QPushButton` widget into the left column
3. Set its properties:
   - `objectName`: `pushButtonCustom`
   - `text`: `My Custom Action`
   - `minimumHeight`: `56`
4. Save (`Ctrl+S`)
5. Add a handler in `src/app_v2_fixed.py`:
   ```python
   # After locating the widget in the relevant setup method:
   self.pushButtonCustom.clicked.connect(self._on_custom_clicked)
   
   # Add method:
   def _on_custom_clicked(self):
       self.serial.send_cmd("CUSTOM_OP")
   ```

## Serial Protocol

The application communicates with ArduinoEDM firmware via JSON-based serial messages.

### Message Format

**Commands (to firmware):**
```
OP\n
OP,ARGS\n
```

Examples:
```
START\n
FEED,100.5\n
TARE,0\n
```

**Status (from firmware):**
```
STAT,{"pos":10.5,"target":12.0,"sps":500,"gap_state":"OPEN","gap_signal":-10,"hx_delta":1024,...}\n
```

**Events (from firmware):**
```
EVT,{"ts":1234.5,"level":"WARN","msg":"Short circuit detected"}\n
```

### Key Commands

| Command | Args | Purpose |
|---------|------|---------|
| `START` | - | Begin EDM cycle |
| `STOP` | - | Stop/E-Stop |
| `HOME` | - | Home to lower limit |
| `RESET` | - | Clear fault flag |
| `JOG` | direction (mm) | Manual jog motion |
| `TARE` | 0 | Zero load cell |
| `SIM` | 0\|1 | Enable/disable simulation |
| `CYCLE_DONE` | 0\|1 | Signal cycle complete |
| `STAT` | - | Request status update |

## Development Notes

### Classes and Modules

**`src.edm_serial.EDMSerial`**
- Manages serial connection in background thread
- Parses STAT/EVT messages
- Provides thread-safe telemetry access

**`src.edm_serial.EDMStat`**
- Dataclass holding current telemetry snapshot
- Fields: pos, target, sps, gap_state, gap_signal, hx_delta, lim_l, lim_u, alarm, fault, locked, sim

**`src.app_v2_fixed.EDMPanelApp`**
- Main QMainWindow
- Canonical runtime implementation used by `run.py`
- Loads `.ui` files at runtime with QUiLoader
- Manages signal/slot connections
- Updates display at 10 Hz

**`src.app` and `src.app_v2`**
- Compatibility wrappers only
- Re-export the current implementation from `src.app_v2_fixed`

**`src.theme`**
- Color palette and stylesheet
- Matches LVGL implementation
- Uses Qt stylesheets for consistent theming

### Adding a New Screen

1. Create `ui/new_screen.ui` in Qt Designer
2. In `src/app_v2_fixed.py`, add an entry to the `screens` list in `_load_ui_screens()`:
   ```python
   ("New Screen", "new_screen.ui", self._setup_new_screen),
   ```
3. Implement `_setup_new_screen(self, widget: QWidget)` to wire controls:
   ```python
   def _setup_new_screen(self, widget: QWidget):
       btn = widget.findChild(QPushButton, "pushButtonCustom")
       if btn is not None:
           btn.clicked.connect(lambda: self.serial.send_cmd("CUSTOM_OP"))
   ```
   No build step needed — `QUiLoader` loads the `.ui` file at runtime.

### Testing the Serial Connection

When you first run the app:

1. **No connection?** Check:
   - Serial port name (edit in `src/app.py` or pass as argument)
   - Baud rate (default 115200)
   - USB driver installed (CH340, FTDI, etc.)

2. **Manual test**:
   ```bash
   # Using Python directly
   python -c "
   from src.edm_serial import EDMSerial
   edm = EDMSerial(port='COM3')
   edm.connect()
   edm.send_cmd('STAT')
   import time; time.sleep(1)
   edm.disconnect()
   "
   ```

## Customization

### Color Scheme

Edit `src/theme.py`:

```python
COLORS = {
    "bg": "#1A1A2E",           # background
    "accent": "#00D4AA",       # highlights
    "green": "#2ECC71",        # active/ready
    # ...
}
```

### Button Sizes

Edit `DIMENSIONS` in `src/theme.py`:

```python
DIMENSIONS = {
    "btn_min_height": 56,      # touch target height
    "border_radius": 8,        # corner radius
    # ...
}
```

### Serial Port Detection

To auto-detect available ports, use `pyserial` tools:

```python
import serial.tools.list_ports

ports = serial.tools.list_ports.comports()
for port, desc, hwid in ports:
    print(f"{port}: {desc}")
```

## Troubleshooting

| Issue | Solution |
|-------|----------|
| ModuleNotFoundError: PySide6 | `pip install -r requirements.txt` |
| Qt Designer not found | Install Qt 6: `choco install qt-installer` (Windows) or `brew install qt` (macOS) |
| Serial port "not found" | Check port name with `python -m serial.tools.list_ports` |
| UI changes don't appear | Relaunch the app — no build step needed, `.ui` files are loaded at runtime |
| App crashes on connect | Check firmware is running and responding (test with serial monitor) |

## License & Attribution

This QtPy implementation mirrors the LVGL panel UI design. Both are part of the ArduinoEDM project.

## Further Reading

- **PySide6 docs**: https://doc.qt.io/qtforpython/
- **Qt Designer**: https://doc.qt.io/qt-6/qtdesigner-manual.html
- **PySerial**: https://pythonhosted.org/pyserial/
- **ArduinoEDM firmware**: See parent README.md
