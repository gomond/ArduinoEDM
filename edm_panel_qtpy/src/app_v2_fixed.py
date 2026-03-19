"""
Main application window for EDM Panel (QUiLoader version)

Uses QUiLoader to load .ui files directly at runtime, bypassing the build step.
This allows direct editing in Qt Designer without needing to rebuild Python code.
"""

import sys
import logging
from pathlib import Path
from typing import Optional, cast
from datetime import datetime

from PySide6.QtWidgets import (
    QMainWindow, QWidget, QVBoxLayout, QHBoxLayout, QLabel, QCheckBox, QComboBox,
    QPushButton, QTabWidget, QFrame, QApplication, QMessageBox, QSpinBox, QDoubleSpinBox,
    QTableWidget, QTableWidgetItem, QTextEdit, QLineEdit, QFileDialog
)
from PySide6.QtUiTools import QUiLoader
from PySide6.QtCore import Qt, QTimer, Signal, QObject, QRect, QSettings
from PySide6.QtGui import QFont, QColor, QPainter, QPaintEvent, QPen, QPainterPath, QKeySequence, QShortcut, QCloseEvent

from src.edm_serial import EDMSerial, ConnectionState, EDMStat, EDMEvent
from src.theme import STYLESHEET, COLORS, DIMENSIONS, get_state_color, get_conn_color

logger = logging.getLogger(__name__)

_MAX_SERVICE_LOG_LINES = 500

# Ops supported by the firmware panel protocol parser (panel_protocol.cpp).
# Used to warn the operator about unrecognised op names in the Service console.
_FIRMWARE_OPS: frozenset[str] = frozenset({
    "STOP", "HOME", "RESET", "GET_STATUS", "GET_CFG", "JOG",
    "TARE", "SIM", "CYCLE_DONE", "FEED_DIR",
    "THRESH", "RATES", "HORIZON", "RETRACT_PULSE", "INVERT_HX",
})

_JOG_PRESETS: dict[str, tuple[float, float]] = {
    "Fine": (0.10, 2.0),
    "Medium": (0.25, 8.0),
    "Fast": (0.75, 60.0),
}


class SignalBridge(QObject):
    """Bridge for threading signals from background serial thread"""
    stat_changed = Signal(EDMStat)
    event_received = Signal(EDMEvent)
    conn_changed = Signal(str)
    cfg_changed = Signal(dict)
    log_line = Signal(str)
    ack_received = Signal(int, str)
    err_received = Signal(int, str, str)


class GapTrendWidget(QWidget):
    """Simple real-time trend plot for gap signal history."""

    def __init__(self, parent: Optional[QWidget] = None):
        super().__init__(parent)
        self._samples: list[float] = []
        self.setMinimumHeight(140)

    def set_samples(self, samples: list[float]):
        self._samples = list(samples)
        self.update()

    def paintEvent(self, event: QPaintEvent):
        del event
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)

        rect = self.rect().adjusted(8, 8, -8, -8)
        painter.fillRect(self.rect(), QColor("#0F3460"))

        grid_pen = QPen(QColor("#1F4E79"))
        grid_pen.setWidth(1)
        painter.setPen(grid_pen)
        for index in range(1, 4):
            y = rect.top() + int(rect.height() * index / 4)
            painter.drawLine(rect.left(), y, rect.right(), y)

        border_pen = QPen(QColor("#2E86C1"))
        border_pen.setWidth(1)
        painter.setPen(border_pen)
        painter.drawRoundedRect(rect, 6, 6)

        if len(self._samples) < 2:
            painter.setPen(QColor("#9FB3C8"))
            painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, "Waiting for gap samples")
            return

        min_value = min(self._samples)
        max_value = max(self._samples)
        if min_value == max_value:
            min_value -= 1.0
            max_value += 1.0

        path = QPainterPath()
        span = max_value - min_value
        width = max(1, rect.width())
        height = max(1, rect.height())

        for index, sample in enumerate(self._samples):
            x = rect.left() + (index / max(1, len(self._samples) - 1)) * width
            normalized = (sample - min_value) / span
            y = rect.bottom() - normalized * height
            if index == 0:
                path.moveTo(x, y)
            else:
                path.lineTo(x, y)

        trend_pen = QPen(QColor(COLORS["accent"]))
        trend_pen.setWidth(2)
        painter.setPen(trend_pen)
        painter.drawPath(path)

        latest_value = self._samples[-1]
        painter.setPen(QColor("#D6EAF8"))
        painter.drawText(rect.adjusted(8, 4, -8, -4), Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignLeft, f"Now {latest_value:.0f}")
        painter.drawText(rect.adjusted(8, 4, -8, -4), Qt.AlignmentFlag.AlignBottom | Qt.AlignmentFlag.AlignRight, f"Range {min_value:.0f} to {max_value:.0f}")


class EDMPanelApp(QMainWindow):
    """Main EDM Control Panel Application"""

    def __init__(self, port: str = "COM3", baudrate: int = 115200):
        super().__init__()
        self.setWindowTitle("EDM Panel Control")
        self.setGeometry(QRect(0, 0, 1280, 800))

        # Initialize serial backend
        self.serial = EDMSerial(port=port, baudrate=baudrate)
        self.signal_bridge = SignalBridge()

        # Wire up serial callbacks to signals
        self.serial.on_stat_changed = lambda s: self.signal_bridge.stat_changed.emit(s)
        self.serial.on_event = lambda e: self.signal_bridge.event_received.emit(e)
        self.serial.on_conn_changed = lambda c: self.signal_bridge.conn_changed.emit(c.value)
        self.serial.on_cfg_changed = lambda cfg: self.signal_bridge.cfg_changed.emit(dict(cfg))
        self.serial.on_log_line = lambda line: self.signal_bridge.log_line.emit(line)
        self.serial.on_ack = lambda cmd_id, op: self.signal_bridge.ack_received.emit(cmd_id, op)
        self.serial.on_err = lambda cmd_id, op, detail: self.signal_bridge.err_received.emit(cmd_id, op, detail)

        # Setup initial state
        self.current_stat = EDMStat()
        self.events = []
        self.gap_signal_history = []  # For charting
        self.current_cfg: dict[str, str] = {}
        self._feed_dir_sync_in_progress = False
        self._setup_sync_in_progress = False
        self.connection_state = ConnectionState.OFFLINE.value
        self._pending_apply_ops: dict[int, str] = {}
        self._apply_errors: list[tuple[str, str]] = []
        self._last_service_info_text = ""
        self._service_refresh_counter = 0
        self._shutdown_in_progress = False
        self._z_zero_offset = 0.0
        self._jog_step_mm = 0.25
        self._jog_speed_mm_s = 8.0
        self._jog_preset = "Medium"
        self._jog_spin_update_in_progress = False
        self._jog_preset_sync_in_progress = False
        self._trend_sample_divider = 5
        self._trend_sample_counter = 0
        self.settings = QSettings("ArduinoEDM", "EDMPanelQtPy")
        self._load_persistent_state()
        self._jog_direction = 0.0

        # Build UI
        self._build_ui()

        # Apply theme
        self.setStyleSheet(STYLESHEET)

        # Register keyboard shortcuts for deterministic app exit.
        self._install_shortcuts()

        # Setup update timer for telemetry
        self.update_timer = QTimer()
        self.update_timer.timeout.connect(self._update_telemetry)
        self.update_timer.start(100)  # 10 Hz update

        # Re-issue jog increments while a jog button is held.
        self._jog_timer = QTimer()
        self._jog_timer.setInterval(120)
        self._jog_timer.timeout.connect(self._send_jog_step)

        # Timeout guard for Apply All Settings batch
        self._apply_timeout_timer = QTimer()
        self._apply_timeout_timer.setSingleShot(True)
        self._apply_timeout_timer.timeout.connect(self._apply_batch_timeout)

        # Connect signals
        self.signal_bridge.stat_changed.connect(self._on_stat_changed)
        self.signal_bridge.event_received.connect(self._on_event_received)
        self.signal_bridge.conn_changed.connect(self._on_conn_changed)
        self.signal_bridge.cfg_changed.connect(self._on_cfg_changed)
        self.signal_bridge.log_line.connect(self._on_log_line)
        self.signal_bridge.ack_received.connect(self._on_ack_received)
        self.signal_bridge.err_received.connect(self._on_err_received)

        # Try to connect on startup
        QTimer.singleShot(500, self._connect_serial)

    def _build_ui(self):
        """Build the main UI structure"""
        central = QWidget()
        self.setCentralWidget(central)

        layout = QVBoxLayout()
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        # Top bar
        self.top_bar = self._build_top_bar()
        layout.addWidget(self.top_bar, 0)

        # Tab widget for screens
        self.tabs = QTabWidget()
        self.tabs.setStyleSheet("""
            QTabBar::tab { min-height: 40px; }
        """)

        # Load screens from .ui files
        self._load_ui_screens()

        layout.addWidget(self.tabs, 1)

        # Bottom bar
        self.bottom_bar = self._build_bottom_bar()
        layout.addWidget(self.bottom_bar, 0)

        central.setLayout(layout)

    def _load_ui_screens(self):
        """Load tabs from .ui files using QUiLoader"""
        loader = QUiLoader()
        ui_dir = Path(__file__).parent.parent / "ui"

        screens = [
            ("Run", "run_screen.ui", self._setup_run_screen),
            ("Setup", "setup_screen.ui", self._setup_setup_screen),
            ("Alarms", "alarms_screen.ui", self._setup_alarms_screen),
            ("Service", "service_screen.ui", self._setup_service_screen),
        ]

        for tab_name, ui_file, setup_func in screens:
            ui_path = ui_dir / ui_file
            if ui_path.exists():
                try:
                    widget = loader.load(str(ui_path), self)
                    if widget is None:
                        raise RuntimeError(f"QUiLoader returned None for {ui_file}")
                    self.tabs.addTab(widget, tab_name)
                    # Call setup function to wire up controls
                    setup_func(widget)
                    logger.info(f"Loaded {tab_name} screen from {ui_file}")
                except Exception as e:
                    logger.error(f"Failed to load {ui_file}: {e}")
                    # Fallback: create empty tab
                    self.tabs.addTab(QWidget(), tab_name)
            else:
                logger.warning(f"UI file not found: {ui_path}")
                self.tabs.addTab(QWidget(), tab_name)

    def _setup_run_screen(self, widget: QWidget):
        """Connect Run screen controls and add chart"""
        # Find UI elements by name
        self.run_checkBoxStartEDM = widget.findChild(QCheckBox, "checkBoxStartEDM")
        self.run_checkBoxSim = widget.findChild(QCheckBox, "checkBoxSim")
        self.run_checkBoxCycleDone = widget.findChild(QCheckBox, "checkBoxCycleDone")
        self.run_pushButtonJogUp = widget.findChild(QPushButton, "pushButtonJogUp")
        self.run_pushButtonJogDown = widget.findChild(QPushButton, "pushButtonJogDown")
        self.run_pushButtonTare = widget.findChild(QPushButton, "pushButtonTare")
        self.run_comboBoxFeedDir = widget.findChild(QComboBox, "comboBoxFeedDir")

        # Telemetry labels
        self.run_label_pos_value = widget.findChild(QLabel, "label_pos_value")
        self.run_label_target_value = widget.findChild(QLabel, "label_target_value")
        self.run_label_sps_value = widget.findChild(QLabel, "label_sps_value")
        self.run_label_gap_state_value = widget.findChild(QLabel, "label_gap_state_value")
        self.run_label_gap_signal_value = widget.findChild(QLabel, "label_gap_signal_value")
        self.run_label_hx_delta_value = widget.findChild(QLabel, "label_hx_delta_value")

        # Status indicators (LED labels)
        self.run_labelLimL = widget.findChild(QLabel, "labelLimL")
        self.run_labelLimU = widget.findChild(QLabel, "labelLimU")
        self.run_labelAlarm = widget.findChild(QLabel, "labelAlarm")
        self.run_labelFault = widget.findChild(QLabel, "labelFault")
        self.run_labelLocked = widget.findChild(QLabel, "labelLocked")
        self.run_labelSim = widget.findChild(QLabel, "labelSim")

        # Chart container
        chart_container = widget.findChild(QWidget, "chartContainer")

        # Wire up button clicks
        if self.run_pushButtonJogUp:
            self.run_pushButtonJogUp.pressed.connect(lambda: self._on_jog_pressed(1.0))
            self.run_pushButtonJogUp.released.connect(self._on_jog_released)

        if self.run_pushButtonJogDown:
            self.run_pushButtonJogDown.pressed.connect(lambda: self._on_jog_pressed(-1.0))
            self.run_pushButtonJogDown.released.connect(self._on_jog_released)

        if self.run_pushButtonTare:
            self.run_pushButtonTare.clicked.connect(lambda: self.serial.send_cmd("TARE", "0"))

        if self.run_checkBoxStartEDM:
            self.run_checkBoxStartEDM.stateChanged.connect(self._on_start_edm_toggled)

        if self.run_checkBoxSim:
            self.run_checkBoxSim.stateChanged.connect(self._on_sim_toggled)

        if self.run_checkBoxCycleDone:
            self.run_checkBoxCycleDone.stateChanged.connect(self._on_cycle_done_toggled)

        if self.run_comboBoxFeedDir:
            self.run_comboBoxFeedDir.currentIndexChanged.connect(self._on_feed_dir_changed)
            self._apply_feed_dir_from_cfg()

        # Setup chart
        if chart_container:
            self._setup_gap_chart(chart_container)

    def _setup_gap_chart(self, container: QWidget):
        """Create and add gap signal chart to container"""
        layout = container.layout()
        if not layout:
            layout = QVBoxLayout()
            layout.setContentsMargins(0, 0, 0, 0)
            container.setLayout(layout)

        while layout.count():
            child = layout.takeAt(0)
            widget = child.widget()
            if widget is not None:
                widget.deleteLater()

        self.gap_trend_widget = GapTrendWidget(container)
        layout.addWidget(self.gap_trend_widget)

    def _setup_setup_screen(self, widget: QWidget):
        """Connect Setup screen controls"""
        self.setup_spinBoxSparkEnter = widget.findChild(QSpinBox, "spinBoxSparkEnter")
        self.setup_spinBoxSparkExit = widget.findChild(QSpinBox, "spinBoxSparkExit")
        self.setup_spinBoxShortEnter = widget.findChild(QSpinBox, "spinBoxShortEnter")
        self.setup_spinBoxShortExit = widget.findChild(QSpinBox, "spinBoxShortExit")
        self.setup_spinBoxFeedRate = widget.findChild(QSpinBox, "spinBoxFeedRate")
        self.setup_spinBoxSparkRate = widget.findChild(QSpinBox, "spinBoxSparkRate")
        self.setup_spinBoxRetractRate = widget.findChild(QSpinBox, "spinBoxRetractRate")
        self.setup_spinBoxHorizon = widget.findChild(QSpinBox, "spinBoxHorizon")
        self.setup_spinBoxRetractPulse = widget.findChild(QSpinBox, "spinBoxRetractPulse")
        self.setup_checkBoxInvertHX = widget.findChild(QCheckBox, "checkBoxInvertHX")
        self.setup_doubleSpinBoxHXFactor = widget.findChild(QDoubleSpinBox, "doubleSpinBoxHXFactor")
        self.setup_comboBoxRecipe = widget.findChild(QComboBox, "comboBoxRecipe")
        self.setup_pushButtonLoadRecipe = widget.findChild(QPushButton, "pushButtonLoadRecipe")
        self.setup_pushButtonSaveRecipe = widget.findChild(QPushButton, "pushButtonSaveRecipe")
        self.setup_pushButtonDuplicateRecipe = widget.findChild(QPushButton, "pushButtonDuplicateRecipe")
        self.setup_pushButtonApplyAll = widget.findChild(QPushButton, "pushButtonApplyAll")

        if self.setup_doubleSpinBoxHXFactor:
            self.setup_doubleSpinBoxHXFactor.setEnabled(False)
            self.setup_doubleSpinBoxHXFactor.setToolTip("HX factor is reported by firmware but not writable via the current panel protocol")

        for spin_box in [
            self.setup_spinBoxSparkEnter,
            self.setup_spinBoxSparkExit,
            self.setup_spinBoxShortEnter,
            self.setup_spinBoxShortExit,
            self.setup_spinBoxFeedRate,
            self.setup_spinBoxSparkRate,
            self.setup_spinBoxRetractRate,
            self.setup_spinBoxHorizon,
            self.setup_spinBoxRetractPulse,
        ]:
            if spin_box:
                spin_box.valueChanged.connect(self._validate_setup_inputs)

        if self.setup_checkBoxInvertHX:
            self.setup_checkBoxInvertHX.stateChanged.connect(self._validate_setup_inputs)

        if self.setup_pushButtonApplyAll:
            self.setup_pushButtonApplyAll.clicked.connect(self._on_apply_all_settings)

        if self.setup_pushButtonLoadRecipe:
            self.setup_pushButtonLoadRecipe.clicked.connect(lambda: self._show_recipe_placeholder("Load Recipe"))
        if self.setup_pushButtonSaveRecipe:
            self.setup_pushButtonSaveRecipe.clicked.connect(lambda: self._show_recipe_placeholder("Save Recipe"))
        if self.setup_pushButtonDuplicateRecipe:
            self.setup_pushButtonDuplicateRecipe.clicked.connect(lambda: self._show_recipe_placeholder("Duplicate Recipe"))

        self._apply_setup_cfg()
        self._validate_setup_inputs()

    def _setup_alarms_screen(self, widget: QWidget):
        """Connect Alarms screen controls"""
        self.alarms_tableWidgetEvents = widget.findChild(QTableWidget, "tableWidgetEvents")
        self.alarms_pushButtonClearLog = widget.findChild(QPushButton, "pushButtonClearLog")
        self.alarms_pushButtonExportLog = widget.findChild(QPushButton, "pushButtonExportLog")
        self.alarms_labelEventCount = widget.findChild(QLabel, "labelEventCount")
        self.alarms_checkBoxFilterInfo = widget.findChild(QCheckBox, "checkBoxFilterInfo")
        self.alarms_checkBoxFilterWarn = widget.findChild(QCheckBox, "checkBoxFilterWarn")
        self.alarms_checkBoxFilterError = widget.findChild(QCheckBox, "checkBoxFilterError")

        if self.alarms_tableWidgetEvents:
            self.alarms_tableWidgetEvents.setColumnCount(4)
            self.alarms_tableWidgetEvents.setHorizontalHeaderLabels(["Timestamp", "Level", "Code", "Message"])

        if self.alarms_pushButtonClearLog:
            self.alarms_pushButtonClearLog.clicked.connect(self._clear_event_log)
        if self.alarms_pushButtonExportLog:
            self.alarms_pushButtonExportLog.clicked.connect(self._export_event_log)

        for checkbox in [self.alarms_checkBoxFilterInfo, self.alarms_checkBoxFilterWarn, self.alarms_checkBoxFilterError]:
            if checkbox:
                checkbox.stateChanged.connect(self._refresh_event_table)

        self._refresh_event_table()

    def _setup_service_screen(self, widget: QWidget):
        """Connect Service screen controls"""
        self.service_textEditDeviceInfo = widget.findChild(QTextEdit, "textEditDeviceInfo")
        self.service_lineEditCommand = widget.findChild(QLineEdit, "lineEditCommand")
        self.service_pushButtonSendCommand = widget.findChild(QPushButton, "pushButtonSendCommand")
        self.service_textEditOutput = widget.findChild(QTextEdit, "textEditOutput")
        self.service_pushButtonClearConsole = widget.findChild(QPushButton, "pushButtonClearConsole")
        self.service_pushButtonStat = widget.findChild(QPushButton, "pushButtonStat")
        self.service_pushButtonInfo = widget.findChild(QPushButton, "pushButtonInfo")
        self.service_pushButtonZero = widget.findChild(QPushButton, "pushButtonZero")
        self.service_pushButtonAlarmClear = widget.findChild(QPushButton, "pushButtonAlarmClear")

        if self.service_pushButtonSendCommand:
            self.service_pushButtonSendCommand.clicked.connect(self._send_manual_command)
        if self.service_lineEditCommand:
            self.service_lineEditCommand.returnPressed.connect(self._send_manual_command)
        if self.service_pushButtonClearConsole:
            self.service_pushButtonClearConsole.clicked.connect(self._clear_console)
        if self.service_pushButtonStat:
            self.service_pushButtonStat.clicked.connect(lambda: self._service_send_known_command("GET_STATUS"))
        if self.service_pushButtonInfo:
            self.service_pushButtonInfo.clicked.connect(lambda: self._service_send_known_command("GET_CFG"))
        if self.service_pushButtonZero:
            self.service_pushButtonZero.clicked.connect(self._show_zero_unavailable)
        if self.service_pushButtonAlarmClear:
            self.service_pushButtonAlarmClear.clicked.connect(lambda: self._service_send_known_command("RESET"))

        self._refresh_service_info()

    def _build_top_bar(self) -> QWidget:
        """Build top status bar"""
        bar = QWidget()
        bar.setFixedHeight(DIMENSIONS["top_height"])
        bar.setStyleSheet(f"background-color: {COLORS['bar']};")

        layout = QHBoxLayout()
        layout.setContentsMargins(12, 8, 12, 8)
        layout.setSpacing(16)

        # State pill (left)
        self.state_pill = QLabel("OFFLINE")
        self.state_pill.setFont(QFont("Segoe UI", 12, QFont.Weight.Bold))
        self.state_pill.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.state_pill.setMinimumWidth(120)
        self.state_pill.setStyleSheet(f"""
            QLabel {{
                background-color: {COLORS['muted']};
                color: {COLORS['bg']};
                border-radius: 16px;
                padding: 4px 12px;
            }}
        """)
        layout.addWidget(self.state_pill)

        # Position/gap info (center)
        self.pos_gap_label = QLabel("Pos: --- mm  |  Gap: OPEN")
        self.pos_gap_label.setFont(QFont("Segoe UI", 11))
        self.pos_gap_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        layout.addWidget(self.pos_gap_label, 1)

        # Live Z DRO + software zero control (front screen)
        self.z_dro_label = QLabel("Z: +0.00 mm")
        self.z_dro_label.setFont(QFont("Consolas", 12, QFont.Weight.Bold))
        self.z_dro_label.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        self.z_dro_label.setMinimumWidth(140)
        layout.addWidget(self.z_dro_label)

        self.btn_z_zero = QPushButton("Zero Z")
        self.btn_z_zero.setMinimumHeight(30)
        self.btn_z_zero.setMinimumWidth(80)
        self.btn_z_zero.clicked.connect(self._on_z_zero_clicked)
        layout.addWidget(self.btn_z_zero)

        self.btn_z_clear = QPushButton("Clear Z")
        self.btn_z_clear.setMinimumHeight(30)
        self.btn_z_clear.setMinimumWidth(80)
        self.btn_z_clear.clicked.connect(self._on_z_clear_clicked)
        layout.addWidget(self.btn_z_clear)

        self.jog_preset_label = QLabel("Jog Preset:")
        self.jog_preset_label.setFont(QFont("Segoe UI", 9))
        layout.addWidget(self.jog_preset_label)

        self.jog_preset_combo = QComboBox()
        self.jog_preset_combo.addItems(["Fine", "Medium", "Fast", "Custom"])
        self.jog_preset_combo.setCurrentText(self._jog_preset)
        self.jog_preset_combo.currentTextChanged.connect(self._on_jog_preset_changed)
        self.jog_preset_combo.setMaximumWidth(100)
        layout.addWidget(self.jog_preset_combo)

        self.jog_step_label = QLabel("Jog Step (mm):")
        self.jog_step_label.setFont(QFont("Segoe UI", 9))
        layout.addWidget(self.jog_step_label)

        self.jog_step_spin = QDoubleSpinBox()
        self.jog_step_spin.setDecimals(2)
        self.jog_step_spin.setRange(0.05, 5.0)
        self.jog_step_spin.setSingleStep(0.05)
        self.jog_step_spin.setValue(self._jog_step_mm)
        self.jog_step_spin.valueChanged.connect(self._on_jog_step_changed)
        self.jog_step_spin.setMaximumWidth(90)
        layout.addWidget(self.jog_step_spin)

        self.jog_speed_label = QLabel("Jog Speed (mm/s):")
        self.jog_speed_label.setFont(QFont("Segoe UI", 9))
        layout.addWidget(self.jog_speed_label)

        self.jog_speed_spin = QDoubleSpinBox()
        self.jog_speed_spin.setDecimals(1)
        self.jog_speed_spin.setRange(0.2, 100.0)
        self.jog_speed_spin.setSingleStep(0.2)
        self.jog_speed_spin.setValue(self._jog_speed_mm_s)
        self.jog_speed_spin.valueChanged.connect(self._on_jog_speed_changed)
        self.jog_speed_spin.setMaximumWidth(100)
        layout.addWidget(self.jog_speed_spin)

        # Connection status (right)
        self.conn_label = QLabel("● OFFLINE")
        self.conn_label.setFont(QFont("Segoe UI", 10))
        self.conn_label.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        layout.addWidget(self.conn_label)

        # Clock
        self.clock_label = QLabel("--:--:--")
        self.clock_label.setFont(QFont("Courier", 10))
        self.clock_label.setMinimumWidth(80)
        layout.addWidget(self.clock_label)

        bar.setLayout(layout)
        return bar

    def _build_bottom_bar(self) -> QWidget:
        """Build bottom command bar"""
        bar = QWidget()
        bar.setFixedHeight(DIMENSIONS["bottom_height"])
        bar.setStyleSheet(f"background-color: {COLORS['bar']};")

        layout = QHBoxLayout()
        layout.setContentsMargins(12, 8, 12, 8)
        layout.setSpacing(16)

        # E-Stop button
        self.btn_stop = QPushButton("■ E-STOP")
        self.btn_stop.setObjectName("stop")
        self.btn_stop.setMinimumHeight(DIMENSIONS["btn_min_height"])
        self.btn_stop.setMinimumWidth(140)
        self.btn_stop.clicked.connect(self._on_stop_clicked)
        layout.addWidget(self.btn_stop)

        # Reset button
        self.btn_reset = QPushButton("↺ RESET")
        self.btn_reset.setObjectName("reset")
        self.btn_reset.setMinimumHeight(DIMENSIONS["btn_min_height"])
        self.btn_reset.setMinimumWidth(140)
        self.btn_reset.clicked.connect(self._on_reset_clicked)
        layout.addWidget(self.btn_reset)

        # Home button
        self.btn_home = QPushButton("⌂ HOME")
        self.btn_home.setObjectName("home")
        self.btn_home.setMinimumHeight(DIMENSIONS["btn_min_height"])
        self.btn_home.setMinimumWidth(140)
        self.btn_home.clicked.connect(self._on_home_clicked)
        layout.addWidget(self.btn_home)

        # Exit button
        self.btn_quit = QPushButton("✕ QUIT")
        self.btn_quit.setObjectName("reset")
        self.btn_quit.setMinimumHeight(DIMENSIONS["btn_min_height"])
        self.btn_quit.setMinimumWidth(140)
        self.btn_quit.clicked.connect(self._request_app_exit)
        layout.addWidget(self.btn_quit)

        layout.addStretch()

        bar.setLayout(layout)
        return bar

    def _install_shortcuts(self):
        """Install app-level shortcuts."""
        self.shortcut_quit = QShortcut(QKeySequence("Ctrl+Q"), self)
        self.shortcut_quit.activated.connect(self._request_app_exit)

        self.shortcut_close = QShortcut(QKeySequence("Ctrl+W"), self)
        self.shortcut_close.activated.connect(self._request_app_exit)

    def _request_app_exit(self):
        """Trigger a clean app shutdown from UI actions or shortcuts."""
        if self._should_confirm_exit() and not self._confirm_exit_dialog():
            return
        self.clean_exit()
        self.close()
        app = QApplication.instance()
        if app is not None:
            # Fallback quit in case close propagation is delayed.
            QTimer.singleShot(50, app.quit)

    def _should_confirm_exit(self) -> bool:
        """Return True when quitting should require operator confirmation."""
        is_online = self.connection_state == ConnectionState.ONLINE.value
        motion_active = self.current_stat.sps > 0
        return is_online or motion_active

    def _confirm_exit_dialog(self) -> bool:
        """Prompt before exit when online or activity is detected."""
        reason_parts: list[str] = []
        if self.connection_state == ConnectionState.ONLINE.value:
            reason_parts.append("controller is ONLINE")
        if self.current_stat.sps > 0:
            reason_parts.append(f"SPS is {self.current_stat.sps:.0f}")

        reason_text = ", ".join(reason_parts) if reason_parts else "controller activity was detected"
        result = QMessageBox.question(
            self,
            "Confirm Exit",
            f"The {reason_text}.\n\nQuit the EDM panel anyway?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
            QMessageBox.StandardButton.No,
        )
        return result == QMessageBox.StandardButton.Yes

    def clean_exit(self):
        """Idempotent shutdown hook to stop timers and close serial safely."""
        if self._shutdown_in_progress:
            return
        self._shutdown_in_progress = True
        logger.info("Shutting down EDM panel")

        try:
            self._save_persistent_state()
            if hasattr(self, 'update_timer'):
                self.update_timer.stop()
            if hasattr(self, '_jog_timer'):
                self._jog_timer.stop()
            if hasattr(self, '_apply_timeout_timer'):
                self._apply_timeout_timer.stop()
            self.serial.disconnect()
        except Exception as exc:
            logger.error("Error during clean exit: %s", exc)

    def _load_persistent_state(self):
        """Load panel state persisted across restarts."""
        raw_offset = self.settings.value("z_zero_offset", 0.0)
        try:
            self._z_zero_offset = float(raw_offset)
        except (TypeError, ValueError):
            self._z_zero_offset = 0.0

        raw_jog_step = self.settings.value("jog_step_mm", 0.25)
        try:
            self._jog_step_mm = min(5.0, max(0.05, float(raw_jog_step)))
        except (TypeError, ValueError):
            self._jog_step_mm = 0.25

        raw_jog_speed = self.settings.value("jog_speed_mm_s", 8.0)
        try:
            self._jog_speed_mm_s = min(100.0, max(0.2, float(raw_jog_speed)))
        except (TypeError, ValueError):
            self._jog_speed_mm_s = 8.0

        raw_jog_preset = str(self.settings.value("jog_preset", "")).strip()
        if raw_jog_preset in {"Fine", "Medium", "Fast", "Custom"}:
            self._jog_preset = raw_jog_preset
        else:
            self._jog_preset = self._preset_for_values(self._jog_step_mm, self._jog_speed_mm_s)

    def _save_persistent_state(self):
        """Persist panel state for next launch."""
        self.settings.setValue("z_zero_offset", self._z_zero_offset)
        self.settings.setValue("jog_step_mm", self._jog_step_mm)
        self.settings.setValue("jog_speed_mm_s", self._jog_speed_mm_s)
        self.settings.setValue("jog_preset", self._jog_preset)
        self.settings.sync()

    def _preset_for_values(self, step_mm: float, speed_mm_s: float) -> str:
        for name, (step, speed) in _JOG_PRESETS.items():
            if abs(step_mm - step) < 0.001 and abs(speed_mm_s - speed) < 0.01:
                return name
        return "Custom"

    def _sync_jog_preset_from_values(self):
        detected = self._preset_for_values(self._jog_step_mm, self._jog_speed_mm_s)
        if detected == self._jog_preset:
            return
        self._jog_preset = detected
        combo = getattr(self, 'jog_preset_combo', None)
        if combo is not None:
            self._jog_preset_sync_in_progress = True
            try:
                combo.setCurrentText(detected)
            finally:
                self._jog_preset_sync_in_progress = False

    def _on_jog_preset_changed(self, preset: str):
        if self._jog_preset_sync_in_progress:
            return
        if preset in _JOG_PRESETS:
            step_mm, speed_mm_s = _JOG_PRESETS[preset]
            self._jog_step_mm = step_mm
            self._jog_speed_mm_s = speed_mm_s
            self._jog_spin_update_in_progress = True
            try:
                self.jog_step_spin.setValue(step_mm)
                self.jog_speed_spin.setValue(speed_mm_s)
            finally:
                self._jog_spin_update_in_progress = False
        self._jog_preset = preset if preset in {"Fine", "Medium", "Fast", "Custom"} else "Custom"
        self._save_persistent_state()

    def _on_jog_step_changed(self, value: float):
        self._jog_step_mm = float(value)
        if not self._jog_spin_update_in_progress:
            self._sync_jog_preset_from_values()
        self._save_persistent_state()

    def _on_jog_speed_changed(self, value: float):
        self._jog_speed_mm_s = float(value)
        if not self._jog_spin_update_in_progress:
            self._sync_jog_preset_from_values()
        self._save_persistent_state()

    def _connect_serial(self):
        """Connect to serial port"""
        if self.serial.connect():
            logger.info("Serial connected")
        else:
            logger.warning(f"Failed to connect to {self.serial.port} — app is functional in offline mode")

    def _update_telemetry(self):
        """Update display from current telemetry (10 Hz)"""
        # Update clock
        now = datetime.now()
        self.clock_label.setText(now.strftime("%H:%M:%S"))

        z_rel = self.current_stat.pos - self._z_zero_offset
        self.z_dro_label.setText(f"Z: {z_rel:+.2f} mm")

        # Update top bar info
        self.pos_gap_label.setText(
            f"Pos: {self.current_stat.pos:.2f} mm  |  "
            f"Gap: {self.current_stat.gap_state}"
        )

        # Update Run screen telemetry if available
        if hasattr(self, 'run_label_pos_value') and self.run_label_pos_value:
            self._set_label_text(self.run_label_pos_value, f"Rel {z_rel:.2f} | Abs {self.current_stat.pos:.2f}")
            self._set_label_text(self.run_label_target_value, f"{self.current_stat.target:.2f}")
            self._set_label_text(self.run_label_sps_value, f"{self.current_stat.sps:.0f}")
            self._set_label_text(self.run_label_gap_state_value, self.current_stat.gap_state)
            self._set_label_text(self.run_label_gap_signal_value, f"{self.current_stat.gap_signal}")
            self._set_label_text(self.run_label_hx_delta_value, f"{self.current_stat.hx_delta}")

            # Update indicators
            self._update_led_indicator(self.run_labelLimL, self.current_stat.lim_l, COLORS["amber"])
            self._update_led_indicator(self.run_labelLimU, self.current_stat.lim_u, COLORS["amber"])
            self._update_led_indicator(self.run_labelAlarm, self.current_stat.alarm, COLORS["red"])
            self._update_led_indicator(self.run_labelFault, self.current_stat.fault, COLORS["red"])
            self._update_led_indicator(self.run_labelLocked, self.current_stat.locked, COLORS["amber"])
            self._update_led_indicator(self.run_labelSim, self.current_stat.sim, COLORS["accent"])

        if hasattr(self, 'gap_trend_widget') and self.gap_trend_widget is not None:
            self._update_gap_chart()

        self._service_refresh_counter += 1
        if self._service_refresh_counter >= 5:
            self._service_refresh_counter = 0
            self._refresh_service_info()

    def _set_label_text(self, label: Optional[QLabel], text: str):
        if label is not None:
            label.setText(text)

    def _update_led_indicator(self, label: Optional[QLabel], is_active: bool, color: str):
        """Update LED indicator color"""
        if label:
            if is_active:
                label.setStyleSheet(f"color: {color}; font-weight: bold;")
            else:
                label.setStyleSheet(f"color: {COLORS['muted']}; font-weight: normal;")

    def _update_gap_chart(self):
        """Update gap signal trend chart with signal history tracking"""
        # Track signal history for future charting integration (keep last 60 points)
        if hasattr(self, 'current_stat') and self.current_stat:
            try:
                self._trend_sample_counter += 1
                if self._trend_sample_counter < self._trend_sample_divider:
                    return
                self._trend_sample_counter = 0

                # In simulation mode, chart the live HX711 delta to visualize sensed load.
                if self.current_stat.sim:
                    trend_sample = float(self.current_stat.hx_delta)
                else:
                    trend_sample = float(self.current_stat.gap_signal)

                self.gap_signal_history.append(trend_sample)
                if len(self.gap_signal_history) > 60:
                    self.gap_signal_history.pop(0)
                trend_widget = getattr(self, 'gap_trend_widget', None)
                if trend_widget is not None:
                    trend_widget.set_samples(self.gap_signal_history)
            except (AttributeError, ValueError):
                pass

    def _on_stat_changed(self, stat: EDMStat):
        """Handle telemetry update from serial thread"""
        self.current_stat = stat
        if hasattr(self, 'gap_trend_widget') and self.gap_trend_widget is not None:
            self._update_gap_chart()

    def _on_cfg_changed(self, cfg: dict[str, str]):
        """Handle configuration snapshot from firmware."""
        self.current_cfg = cfg
        self._apply_feed_dir_from_cfg()
        self._apply_setup_cfg()

    def _on_event_received(self, evt: EDMEvent):
        """Handle event log entry from serial thread"""
        self.events.append(evt)
        logger.info(f"[{evt.level}] {evt.message}")
        self._append_service_output(f"EVT {evt.level} {evt.code}: {evt.message}")
        self._refresh_event_table()

    def _on_conn_changed(self, state: str):
        """Handle connection state change"""
        self.connection_state = state
        color = get_conn_color(state)
        self.conn_label.setText(f"● {state}")
        self.conn_label.setStyleSheet(f"color: {color};")
        self.state_pill.setText(state)
        self.state_pill.setStyleSheet(f"""
            QLabel {{
                background-color: {color};
                color: {COLORS['bg']};
                border-radius: 16px;
                padding: 4px 12px;
            }}
        """)
        self._refresh_service_info()

    def _on_log_line(self, line: str):
        # Skip high-rate telemetry/heartbeat frames to keep UI responsive.
        if line.startswith("RX STAT,") or line.startswith("RX HB,"):
            return
        self._append_service_output(line)

    def _refresh_event_table(self):
        table = getattr(self, 'alarms_tableWidgetEvents', None)
        if table is None:
            return

        visible_levels = self._selected_alarm_levels()
        filtered_events = [event for event in reversed(self.events) if event.level.upper() in visible_levels]
        table.setRowCount(len(filtered_events))

        for row_index, event in enumerate(filtered_events):
            table.setItem(row_index, 0, QTableWidgetItem(f"{event.timestamp:.0f}"))
            table.setItem(row_index, 1, QTableWidgetItem(event.level))
            table.setItem(row_index, 2, QTableWidgetItem(event.code))
            table.setItem(row_index, 3, QTableWidgetItem(event.message))

        count_label = getattr(self, 'alarms_labelEventCount', None)
        if count_label is not None:
            count_label.setText(f"Total Events: {len(filtered_events)}")

    def _selected_alarm_levels(self) -> set[str]:
        selected: set[str] = set()
        if getattr(self, 'alarms_checkBoxFilterInfo', None) and self.alarms_checkBoxFilterInfo.isChecked():
            selected.add("INFO")
        if getattr(self, 'alarms_checkBoxFilterWarn', None) and self.alarms_checkBoxFilterWarn.isChecked():
            selected.add("WARN")
        if getattr(self, 'alarms_checkBoxFilterError', None) and self.alarms_checkBoxFilterError.isChecked():
            selected.update({"ERROR", "FAULT"})
        return selected

    def _clear_event_log(self):
        self.events.clear()
        self._refresh_event_table()

    def _export_event_log(self):
        file_path, _ = QFileDialog.getSaveFileName(self, "Export Event Log", "event_log.csv", "CSV Files (*.csv)")
        if not file_path:
            return

        with open(file_path, "w", encoding="utf-8") as handle:
            handle.write("timestamp,level,code,message\n")
            for event in reversed(self.events):
                message = event.message.replace('"', '""')
                handle.write(f'{event.timestamp:.0f},{event.level},{event.code},"{message}"\n')

        self._append_service_output(f"Exported event log to {file_path}")

    def _refresh_service_info(self):
        info_widget = getattr(self, 'service_textEditDeviceInfo', None)
        if info_widget is None:
            return

        counts = self.serial.get_message_counts()
        heartbeat_age = self.serial.get_last_heartbeat_age_ms()
        heartbeat_text = f"{heartbeat_age} ms" if heartbeat_age >= 0 else "n/a"

        lines = [
            "Device: ArduinoEDM",
            "Board: UNO R4 Minima",
            f"Serial Port: {self.serial.port}",
            f"Baudrate: {self.serial.baudrate}",
            f"Connection: {self.connection_state}",
            "Protocol: Panel CSV v1 (CRC optional)",
            f"Heartbeat Age: {heartbeat_text}",
            f"STAT Frames: {counts.get('STAT', 0)}",
            f"EVT Frames: {counts.get('EVT', 0)}",
            f"ACK Frames: {counts.get('ACK', 0)}",
            f"ERR Frames: {counts.get('ERR', 0)}",
            f"RSP Frames: {counts.get('RSP', 0)}",
            f"HB Sent: {counts.get('HB', 0)}",
            f"CRC Errors: {counts.get('CRC_ERR', 0)}",
            f"Lower Limit: {'ON' if self.current_stat.lim_l else 'OFF'}",
            f"Upper Limit: {'ON' if self.current_stat.lim_u else 'OFF'}",
            f"Alarm Input: {'ON' if self.current_stat.alarm else 'OFF'}",
            f"Fault: {'YES' if self.current_stat.fault else 'NO'}",
            f"Locked: {'YES' if self.current_stat.locked else 'NO'}",
            f"Sim Enabled: {'YES' if self.current_stat.sim else 'NO'}",
        ]
        content = "\n".join(lines)
        if content != self._last_service_info_text:
            self._last_service_info_text = content
            info_widget.setPlainText(content)

    def _append_service_output(self, line: str):
        output = getattr(self, 'service_textEditOutput', None)
        if output is not None:
            output.append(line)
            # Trim oldest lines to prevent unbounded QTextEdit growth.
            doc = output.document()
            while doc.blockCount() > _MAX_SERVICE_LOG_LINES:
                cursor = output.textCursor()
                cursor.movePosition(cursor.MoveOperation.Start)
                cursor.select(cursor.SelectionType.BlockUnderCursor)
                cursor.removeSelectedText()
                cursor.deleteChar()

    def _clear_console(self):
        output = getattr(self, 'service_textEditOutput', None)
        if output is not None:
            output.clear()

    def _service_send_known_command(self, op: str, args: Optional[str] = None):
        if self.serial.send_cmd(op, args):
            self._append_service_output(f"TX CMD {op}{',' + args if args else ''}")
        else:
            self._append_service_output(f"TX FAILED {op}")

    def _send_manual_command(self):
        command_input = getattr(self, 'service_lineEditCommand', None)
        if command_input is None:
            return

        raw_text = command_input.text().strip()
        if not raw_text:
            return

        parts = [part.strip() for part in raw_text.split(',')]
        op = parts[0].upper()
        args = ','.join(parts[1:]) if len(parts) > 1 else None

        if op not in _FIRMWARE_OPS:
            self._append_service_output(f"WARN: '{op}' is not in the known firmware op list — sending anyway")

        if self.serial.send_cmd(op, args):
            self._append_service_output(f"TX CMD {op}{',' + args if args else ''}")
            command_input.clear()
        else:
            self._append_service_output(f"TX FAILED {op}")

    def _show_zero_unavailable(self):
        QMessageBox.information(
            self,
            "ZERO Unavailable",
            "The current firmware panel parser does not implement the ZERO operation. Use the serial CLI or add ZERO support in panel_protocol.cpp first.",
        )

    def _on_stop_clicked(self):
        """E-Stop button pressed"""
        self.serial.send_cmd("STOP")

    def _on_reset_clicked(self):
        """Reset fault button pressed"""
        self.serial.send_cmd("RESET")

    def _on_home_clicked(self):
        """Home button pressed"""
        self.serial.send_cmd("HOME")

    def _on_z_zero_clicked(self):
        """Set software Z-zero reference to the current axis position."""
        self._z_zero_offset = self.current_stat.pos
        self._save_persistent_state()
        z_rel = self.current_stat.pos - self._z_zero_offset
        self.z_dro_label.setText(f"Z: {z_rel:+.2f} mm")
        self._append_service_output(f"Set Z zero at absolute position {self.current_stat.pos:.3f} mm")

    def _on_z_clear_clicked(self):
        """Clear software Z-zero and return DRO to absolute position."""
        self._z_zero_offset = 0.0
        self._save_persistent_state()
        z_rel = self.current_stat.pos - self._z_zero_offset
        self.z_dro_label.setText(f"Z: {z_rel:+.2f} mm")
        self._append_service_output("Cleared Z zero offset")

    def _on_jog_pressed(self, direction: float):
        """Jog button pressed"""
        self._jog_direction = direction
        self._send_jog_step()
        if not self._jog_timer.isActive():
            self._jog_timer.start()

    def _on_jog_released(self):
        """Jog button released"""
        self._jog_timer.stop()
        self._jog_direction = 0.0
        self.serial.send_cmd("STOP")

    def _send_jog_step(self):
        """Send one incremental jog command while hold-to-jog is active."""
        if self._jog_direction == 0.0:
            return
        delta_mm = self._jog_direction * self._jog_step_mm
        self.serial.send_cmd("JOG", f"{delta_mm:.3f},{self._jog_speed_mm_s:.2f}")

    def _on_start_edm_toggled(self, state):
        """Start EDM toggle"""
        is_checked = state == Qt.CheckState.Checked.value
        logger.info("Start EDM toggled to %s, but no dedicated START panel op exists in firmware yet", is_checked)

    def _on_sim_toggled(self, state):
        """Simulation toggle"""
        is_checked = state == Qt.CheckState.Checked.value
        self.serial.send_cmd("SIM", "1" if is_checked else "0")

    def _on_cycle_done_toggled(self, state):
        """Cycle complete toggle"""
        is_checked = state == Qt.CheckState.Checked.value
        self.serial.send_cmd("CYCLE_DONE", "1" if is_checked else "0")

    def _on_feed_dir_changed(self, index: int):
        """Feed direction selector changed."""
        if self._feed_dir_sync_in_progress:
            return
        direction = "1" if index == 0 else "0"
        self.serial.send_cmd("FEED_DIR", direction)

    def _apply_feed_dir_from_cfg(self):
        """Sync feed direction combo from firmware config snapshot."""
        if not hasattr(self, 'run_comboBoxFeedDir') or self.run_comboBoxFeedDir is None:
            return

        feed_dir = self.current_cfg.get("feedDir")
        if feed_dir not in {"0", "1"}:
            return

        combo_index = 0 if feed_dir == "1" else 1
        if self.run_comboBoxFeedDir.currentIndex() == combo_index:
            return

        self._feed_dir_sync_in_progress = True
        try:
            self.run_comboBoxFeedDir.setCurrentIndex(combo_index)
        finally:
            self._feed_dir_sync_in_progress = False

    def _apply_setup_cfg(self):
        """Sync Setup tab controls from firmware config snapshot."""
        if self._setup_sync_in_progress:
            return

        self._setup_sync_in_progress = True
        try:
            self._set_spin_value(getattr(self, 'setup_spinBoxSparkEnter', None), self.current_cfg.get("sparkEnter"))
            self._set_spin_value(getattr(self, 'setup_spinBoxSparkExit', None), self.current_cfg.get("sparkExit"))
            self._set_spin_value(getattr(self, 'setup_spinBoxShortEnter', None), self.current_cfg.get("shortEnter"))
            self._set_spin_value(getattr(self, 'setup_spinBoxShortExit', None), self.current_cfg.get("shortExit"))
            self._set_spin_value(getattr(self, 'setup_spinBoxFeedRate', None), self.current_cfg.get("feedRate"))
            self._set_spin_value(getattr(self, 'setup_spinBoxSparkRate', None), self.current_cfg.get("sparkRate"))
            self._set_spin_value(getattr(self, 'setup_spinBoxRetractRate', None), self.current_cfg.get("retractRate"))
            self._set_spin_value(getattr(self, 'setup_spinBoxHorizon', None), self.current_cfg.get("horizon"))
            self._set_spin_value(getattr(self, 'setup_spinBoxRetractPulse', None), self.current_cfg.get("retractPulse"))

            invert_hx = self.current_cfg.get("invertHx")
            if self.setup_checkBoxInvertHX and invert_hx in {"0", "1"}:
                self.setup_checkBoxInvertHX.setChecked(invert_hx == "1")

            hx_factor = self.current_cfg.get("hxFactor")
            if self.setup_doubleSpinBoxHXFactor and hx_factor is not None:
                try:
                    self.setup_doubleSpinBoxHXFactor.setValue(float(hx_factor))
                except ValueError:
                    pass
        finally:
            self._setup_sync_in_progress = False

        self._validate_setup_inputs()

    def _set_spin_value(self, widget: Optional[QSpinBox], value: Optional[str]):
        if widget is None or value is None:
            return
        try:
            widget.setValue(int(float(value)))
        except ValueError:
            return

    def _validate_setup_inputs(self):
        """Validate Setup inputs and enable apply only when safe."""
        if self._setup_sync_in_progress:
            return

        issues: list[str] = []

        spark_enter = self._spin_value(getattr(self, 'setup_spinBoxSparkEnter', None))
        spark_exit = self._spin_value(getattr(self, 'setup_spinBoxSparkExit', None))
        short_enter = self._spin_value(getattr(self, 'setup_spinBoxShortEnter', None))
        short_exit = self._spin_value(getattr(self, 'setup_spinBoxShortExit', None))
        feed_rate = self._spin_value(getattr(self, 'setup_spinBoxFeedRate', None))
        spark_rate = self._spin_value(getattr(self, 'setup_spinBoxSparkRate', None))
        retract_rate = self._spin_value(getattr(self, 'setup_spinBoxRetractRate', None))
        horizon = self._spin_value(getattr(self, 'setup_spinBoxHorizon', None))
        retract_pulse = self._spin_value(getattr(self, 'setup_spinBoxRetractPulse', None))

        if min(spark_enter, spark_exit, short_enter, short_exit) <= 0:
            issues.append("Thresholds must be positive")
        if not (spark_exit < spark_enter < short_enter and short_exit < short_enter):
            issues.append("Threshold ordering must satisfy spark_exit < spark_enter < short_enter and short_exit < short_enter")
        if min(feed_rate, spark_rate, retract_rate) <= 0:
            issues.append("Rates must be positive")
        if not (100 <= horizon <= 20000):
            issues.append("Horizon must be between 100 and 20000 ticks")
        if not (1 <= retract_pulse <= 5000):
            issues.append("Retract pulse must be between 1 and 5000 ticks")

        apply_button = getattr(self, 'setup_pushButtonApplyAll', None)
        if apply_button is not None:
            apply_button.setEnabled(not issues)
            apply_button.setToolTip("\n".join(issues) if issues else "Send all Setup values to the controller")

    def _spin_value(self, widget: Optional[QSpinBox]) -> int:
        return widget.value() if widget is not None else 0

    def _on_ack_received(self, cmd_id: int, op: str):
        """Handle ACK from firmware — clear the op from the pending apply batch."""
        if cmd_id in self._pending_apply_ops:
            self._pending_apply_ops.pop(cmd_id)
            self._check_apply_complete()

    def _on_err_received(self, cmd_id: int, op: str, detail: str):
        """Handle ERR from firmware — record the failure and advance the pending batch."""
        if cmd_id in self._pending_apply_ops:
            self._pending_apply_ops.pop(cmd_id)
            self._apply_errors.append((op, detail))
            self._check_apply_complete()

    def _check_apply_complete(self):
        """Show the apply result dialog once all pending ops have received ACK or ERR."""
        if self._pending_apply_ops:
            return
        self._apply_timeout_timer.stop()
        apply_button = getattr(self, 'setup_pushButtonApplyAll', None)
        if apply_button is not None:
            apply_button.setText("Apply All Settings")
            apply_button.setEnabled(True)
        self.serial.send_cmd("GET_CFG")
        if self._apply_errors:
            lines = "\n".join(f"  \u2717 {op}: {detail}" for op, detail in self._apply_errors)
            QMessageBox.warning(self, "Apply Errors", f"Some settings were rejected by the controller:\n{lines}")
        else:
            QMessageBox.information(self, "Settings Applied", "All settings were accepted by the controller.")

    def _apply_batch_timeout(self):
        """Called if firmware does not respond to all apply commands within 3 seconds."""
        remaining = list(self._pending_apply_ops.values())
        self._pending_apply_ops.clear()
        if remaining:
            self._apply_errors.append(("(timeout)", f"No response for: {', '.join(remaining)}"))
        self._check_apply_complete()

    def _on_apply_all_settings(self):
        """Send the Setup tab values to firmware."""
        self._validate_setup_inputs()
        apply_button = getattr(self, 'setup_pushButtonApplyAll', None)
        spark_enter = getattr(self, 'setup_spinBoxSparkEnter', None)
        spark_exit = getattr(self, 'setup_spinBoxSparkExit', None)
        short_enter = getattr(self, 'setup_spinBoxShortEnter', None)
        short_exit = getattr(self, 'setup_spinBoxShortExit', None)
        feed_rate = getattr(self, 'setup_spinBoxFeedRate', None)
        spark_rate = getattr(self, 'setup_spinBoxSparkRate', None)
        retract_rate = getattr(self, 'setup_spinBoxRetractRate', None)
        horizon = getattr(self, 'setup_spinBoxHorizon', None)
        retract_pulse = getattr(self, 'setup_spinBoxRetractPulse', None)

        if apply_button is None or not apply_button.isEnabled():
            QMessageBox.warning(self, "Invalid Settings", apply_button.toolTip() if apply_button else "Setup values are invalid")
            return

        required_widgets = [
            spark_enter,
            spark_exit,
            short_enter,
            short_exit,
            feed_rate,
            spark_rate,
            retract_rate,
            horizon,
            retract_pulse,
        ]
        if any(widget is None for widget in required_widgets):
            QMessageBox.warning(self, "Setup Unavailable", "One or more Setup controls are missing from the UI file.")
            return

        spark_enter_widget = cast(QSpinBox, spark_enter)
        spark_exit_widget = cast(QSpinBox, spark_exit)
        short_enter_widget = cast(QSpinBox, short_enter)
        short_exit_widget = cast(QSpinBox, short_exit)
        feed_rate_widget = cast(QSpinBox, feed_rate)
        spark_rate_widget = cast(QSpinBox, spark_rate)
        retract_rate_widget = cast(QSpinBox, retract_rate)
        horizon_widget = cast(QSpinBox, horizon)
        retract_pulse_widget = cast(QSpinBox, retract_pulse)

        commands = [
            ("THRESH", f"{spark_enter_widget.value()},{spark_exit_widget.value()},{short_enter_widget.value()},{short_exit_widget.value()}"),
            ("RATES", f"{feed_rate_widget.value()},{spark_rate_widget.value()},{retract_rate_widget.value()}"),
            ("HORIZON", str(horizon_widget.value())),
            ("RETRACT_PULSE", str(retract_pulse_widget.value())),
            ("INVERT_HX", "1" if self.setup_checkBoxInvertHX and self.setup_checkBoxInvertHX.isChecked() else "0"),
        ]

        self._pending_apply_ops = {}
        self._apply_errors = []
        for op, args in commands:
            cmd_id = self.serial.send_cmd(op, args)
            if cmd_id == 0:
                self._apply_errors.append((op, "failed to send (serial error)"))
            else:
                self._pending_apply_ops[cmd_id] = op

        if not self._pending_apply_ops:
            QMessageBox.warning(
                self,
                "Apply Failed",
                "All commands failed to send. Check the serial connection.",
            )
            return

        apply_button.setText("Sending\u2026")
        apply_button.setEnabled(False)
        self._apply_timeout_timer.start(3000)
        # Result dialog appears via _check_apply_complete once all ACK/ERR responses arrive

    def _show_recipe_placeholder(self, action: str):
        """Recipe buttons are UI-only until a persistence format is defined."""
        recipe_combo = getattr(self, 'setup_comboBoxRecipe', None)
        recipe_name = recipe_combo.currentText() if recipe_combo is not None else "Default"
        QMessageBox.information(
            self,
            action,
            f"{action} for recipe '{recipe_name}' is not implemented yet. The current firmware protocol has no recipe storage commands.",
        )

    def closeEvent(self, event: QCloseEvent):
        """Clean up on application close"""
        if not self._shutdown_in_progress and self._should_confirm_exit() and not self._confirm_exit_dialog():
            event.ignore()
            return
        self.clean_exit()
        event.accept()


def main():
    """Entry point"""
    logging.basicConfig(
        level=logging.DEBUG,
        format='%(asctime)s - %(name)s - %(levelname)s - %(message)s'
    )

    app = QApplication.instance() or QApplication(sys.argv)

    # Determine port from environment or command line
    port = "COM3"  # Default for Windows; adjust as needed
    if len(sys.argv) > 1:
        port = sys.argv[1]

    window = EDMPanelApp(port=port)
    app.aboutToQuit.connect(window.clean_exit)
    window.show()

    sys.exit(app.exec())


if __name__ == "__main__":
    main()
