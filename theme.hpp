// theme.hpp - one dark theme for the whole app (palette + style sheet). Colours live here.
#pragma once
#include <QtWidgets>

namespace theme {
inline const char *BG = "#121416", *SURFACE = "#1b1e22", *RAISED = "#262a30", *LINE = "#31363d", *TEXT = "#edeee8",
                  *MUTED = "#9aa3ad", *ACCENT = "#9cc474", *LINK = "#a9d0e8", *SQ_LIGHT = "#ecead6", *SQ_DARK = "#6e8f66";

inline void apply(QApplication &app) {
	app.setStyle("Fusion");
	QFont f = app.font();
	f.setFamilies({"Inter", "Noto Sans", "Cantarell", "DejaVu Sans"});
	if (f.pointSizeF() < 10) f.setPointSizeF(10);
	app.setFont(f);
	QPalette p;
	p.setColor(QPalette::Window, QColor(BG));
	p.setColor(QPalette::WindowText, QColor(TEXT));
	p.setColor(QPalette::Base, QColor(SURFACE));
	p.setColor(QPalette::AlternateBase, QColor(RAISED));
	p.setColor(QPalette::Text, QColor(TEXT));
	p.setColor(QPalette::PlaceholderText, QColor(MUTED));
	p.setColor(QPalette::Button, QColor(RAISED));
	p.setColor(QPalette::ButtonText, QColor(TEXT));
	p.setColor(QPalette::Highlight, QColor("#3d5a38"));
	p.setColor(QPalette::HighlightedText, Qt::white);
	p.setColor(QPalette::Link, QColor(LINK));
	p.setColor(QPalette::ToolTipBase, QColor(RAISED));
	p.setColor(QPalette::ToolTipText, QColor(TEXT));
	p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#5d6873"));
	p.setColor(QPalette::Disabled, QPalette::Text, QColor("#5d6873"));
	app.setPalette(p);
	QString s = R"(
QMainWindow, QDialog { background:@bg; }
QMenuBar { background:@bg; border-bottom:1px solid @line; padding:2px 6px; }
QMenuBar::item { padding:5px 10px; border-radius:6px; background:transparent; }
QMenuBar::item:selected, QMenu::item:selected { background:@raised; }
QMenu { background:@surface; border:1px solid @line; padding:5px; }
QMenu::item { padding:7px 22px; border-radius:5px; }
QTabWidget::pane { border:none; border-top:1px solid @line; }
QTabBar::tab { background:transparent; color:@muted; padding:10px 18px; border:none; border-bottom:3px solid transparent; font-weight:600; }
QTabBar::tab:selected { color:@text; border-bottom:3px solid @accent; }
QTabBar::tab:hover { color:@text; }
QPushButton, QToolButton { background:@raised; border:1px solid @line; border-radius:8px; padding:8px 14px; font-weight:600; }
QPushButton:hover, QToolButton:hover { border-color:#56655b; background:#2d3732; }
QPushButton:pressed, QToolButton:pressed { background:@surface; }
QPushButton:focus, QToolButton:focus { border-color:@accent; }
QPushButton#primary, QToolButton#primary { background:@accent; border-color:@accent; color:#12190d; font-weight:700; }
QPushButton#primary:hover, QToolButton#primary:hover { background:#aed388; }
QPushButton#primary:disabled { background:@raised; border-color:@line; color:#5d6873; }
QToolButton::menu-indicator { image:none; }
QTextBrowser, QPlainTextEdit, QListWidget { background:@surface; border:1px solid @line; border-radius:10px; padding:10px; }
QLineEdit, QSpinBox, QComboBox { background:@surface; border:1px solid @line; border-radius:7px; padding:5px 8px; min-height:20px; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus { border-color:@accent; }
QListWidget::item { padding:6px 8px; border-radius:6px; }
QListWidget::item:selected { background:#3d5a38; }
QProgressBar { background:@surface; border:1px solid @line; border-radius:6px; text-align:center; min-height:18px; }
QProgressBar::chunk { background:#3d5a38; border-radius:5px; }
QScrollBar:vertical { background:transparent; width:10px; margin:2px; }
QScrollBar::handle:vertical { background:#46524a; border-radius:3px; min-height:30px; }
QScrollBar:horizontal { background:transparent; height:10px; margin:2px; }
QScrollBar::handle:horizontal { background:#46524a; border-radius:3px; min-width:30px; }
QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; }
QScrollBar::add-page, QScrollBar::sub-page { background:none; }
QSplitter::handle { background:transparent; }
QSplitter::handle:hover { background:@line; }
QToolTip { background:@raised; color:@text; border:1px solid @line; padding:5px; }
QFrame#banner { background:#3a2f19; border:1px solid #7a5f28; border-radius:8px; }
QLabel#muted { color:@muted; }
QLabel#player { font-weight:700; }
)";
	s.replace("@bg", BG).replace("@surface", SURFACE).replace("@raised", RAISED).replace("@line", LINE).replace("@text", TEXT).replace("@muted", MUTED).replace("@accent", ACCENT);
	app.setStyleSheet(s);
}
} // namespace theme
