"""
Theme and styling constants for EDM Panel UI
"""

# Color palette (matching LVGL implementation)
COLORS = {
    "bg": "#1A1A2E",           # very dark blue — background
    "bar": "#16213E",          # slightly lighter — top/bottom bars
    "card": "#0F3460",         # telemetry card background
    "accent": "#00D4AA",       # cyan-green — highlights
    "green": "#2ECC71",        # ready / running
    "amber": "#F39C12",        # warning / locked
    "red": "#E74C3C",          # fault / stop
    "blue": "#3498DB",         # info / navigation
    "text": "#F0F0F0",         # primary text
    "muted": "#95A5A6",        # secondary text
}

# Dimensions
DIMENSIONS = {
    "top_height": 60,
    "bottom_height": 80,
    "tab_bar_height": 50,
    "btn_min_height": 56,      # minimum touch target height
    "border_radius": 8,
    "spacing": 8,
}

# Stylesheet
STYLESHEET = f"""
QWidget {{
    background-color: {COLORS['bg']};
    color: {COLORS['text']};
}}

QLabel {{
    color: {COLORS['text']};
}}

QLabel#title {{
    font-size: 16px;
    font-weight: bold;
    color: {COLORS['accent']};
}}

QLabel#value {{
    font-size: 18px;
    font-weight: bold;
    color: {COLORS['accent']};
}}

QLabel#secondary {{
    color: {COLORS['muted']};
    font-size: 12px;
}}

QPushButton {{
    background-color: {COLORS['card']};
    color: {COLORS['text']};
    border: 1px solid {COLORS['accent']};
    border-radius: {DIMENSIONS['border_radius']}px;
    padding: 8px 16px;
    font-size: 14px;
    min-height: {DIMENSIONS['btn_min_height']}px;
}}

QPushButton:hover {{
    background-color: {COLORS['accent']};
    color: {COLORS['bg']};
}}

QPushButton:pressed {{
    background-color: {COLORS['accent']};
}}

QPushButton#stop {{
    background-color: {COLORS['red']};
    border: 1px solid {COLORS['red']};
}}

QPushButton#stop:hover {{
    background-color: #B13A26;
}}

QPushButton#reset {{
    background-color: {COLORS['amber']};
    border: 1px solid {COLORS['amber']};
}}

QPushButton#reset:hover {{
    background-color: #C87D0A;
}}

QPushButton#home {{
    background-color: {COLORS['blue']};
    border: 1px solid {COLORS['blue']};
}}

QPushButton#home:hover {{
    background-color: #2476B8;
}}

QGroupBox {{
    background-color: {COLORS['card']};
    border: 1px solid {COLORS['accent']};
    border-radius: {DIMENSIONS['border_radius']}px;
    margin-top: 8px;
    padding-top: 8px;
    color: {COLORS['text']};
}}

QGroupBox::title {{
    subcontrol-origin: margin;
    left: 8px;
    padding: 0 3px 0 3px;
}}

QLineEdit {{
    background-color: {COLORS['bg']};
    border: 1px solid {COLORS['muted']};
    border-radius: 4px;
    color: {COLORS['text']};
    padding: 5px;
}}

QLineEdit:focus {{
    border: 2px solid {COLORS['accent']};
}}

QSpinBox, QDoubleSpinBox {{
    background-color: {COLORS['bg']};
    border: 1px solid {COLORS['muted']};
    border-radius: 4px;
    color: {COLORS['text']};
    padding: 5px;
}}

QComboBox {{
    background-color: {COLORS['card']};
    border: 1px solid {COLORS['muted']};
    border-radius: 4px;
    color: {COLORS['text']};
    padding: 5px;
}}

QComboBox::drop-down {{
    border: none;
}}

QCheckBox, QRadioButton {{
    color: {COLORS['text']};
}}

QCheckBox::indicator, QRadioButton::indicator {{
    width: 18px;
    height: 18px;
}}

QCheckBox::indicator:checked {{
    background-color: {COLORS['green']};
}}

QTabWidget::pane {{
    border: 1px solid {COLORS['accent']};
    background-color: {COLORS['bg']};
}}

QTabBar::tab {{
    background-color: {COLORS['card']};
    color: {COLORS['text']};
    padding: 6px 20px;
    margin-right: 2px;
    border: 1px solid {COLORS['muted']};
    border-bottom: none;
    border-radius: {DIMENSIONS['border_radius']}px {DIMENSIONS['border_radius']}px 0 0;
}}

QTabBar::tab:selected {{
    background-color: {COLORS['bg']};
    border-color: {COLORS['accent']};
    color: {COLORS['accent']};
}}

QTabBar::tab:hover {{
    background-color: {COLORS['accent']};
    color: {COLORS['bg']};
}}

QTextEdit {{
    background-color: {COLORS['bg']};
    border: 1px solid {COLORS['muted']};
    border-radius: 4px;
    color: {COLORS['text']};
}}

QScrollBar:vertical {{
    background-color: {COLORS['card']};
    width: 12px;
    border-radius: 6px;
}}

QScrollBar::handle:vertical {{
    background-color: {COLORS['accent']};
    border-radius: 6px;
}}

QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {{
    border: none;
    background: none;
}}
"""

# Status pill colors
def get_state_color(state: str) -> str:
    """Get color for machine state pill"""
    state_colors = {
        "LOCKED": COLORS["amber"],
        "RUN": COLORS["green"],
        "FAULT": COLORS["red"],
        "IDLE": COLORS["muted"],
    }
    return state_colors.get(state, COLORS["muted"])


def get_conn_color(conn_state: str) -> str:
    """Get color for connection status"""
    conn_colors = {
        "ONLINE": COLORS["green"],
        "OFFLINE": COLORS["red"],
        "LINK_LOST": COLORS["amber"],
    }
    return conn_colors.get(conn_state, COLORS["red"])
