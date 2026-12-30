#ifndef _WIN32

#include "linux_platform.h"

#include <QAbstractNativeEventFilter>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingReply>
#include <QDir>
#include <QEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>
#include <QSocketNotifier>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <SDL.h>

#ifdef HAVE_LAYERSHELLQT
#include <LayerShellQt/Window>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <clocale>
#include <csignal>
#include <cstring>
#include <fstream>
#include <ifaddrs.h>
#include <linux/input.h>
#include <mutex>
#include <net/if.h>
#include <sstream>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

#ifdef HAVE_X11
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/extensions/shape.h>
#include <X11/keysym.h>
#include <xcb/xcb.h>
#undef None
#undef Bool
#undef Status
#undef KeyPress
#undef KeyRelease
#undef FocusIn
#undef FocusOut
#endif

// D-Bus struct for org.freedesktop.portal.GlobalShortcuts::BindShortcuts
using PortalShortcut = QPair<QString, QVariantMap>;
using PortalShortcutList = QList<PortalShortcut>;
Q_DECLARE_METATYPE(PortalShortcut)
Q_DECLARE_METATYPE(PortalShortcutList)

struct LinuxWindow
{
	QWidget* widget = nullptr;
	bool isPeek = false;
};

namespace
{
	std::unique_ptr<QApplication> g_qtApp;
	LinuxPlatformCallbacks g_cb;

	bool IsWaylandSession()
	{
		return QGuiApplication::platformName().startsWith(QStringLiteral("wayland"), Qt::CaseInsensitive);
	}

	bool IsX11Session()
	{
		return QGuiApplication::platformName().startsWith(QStringLiteral("xcb"), Qt::CaseInsensitive);
	}

	// ---------------------------------------------------------------------
	// Physical XKB scancode (evdev + 8) & Qt::Key -> Windows VK_* mapping.
	// Using physical scancodes first guarantees keyboard controls work
	// identically regardless of active keyboard layout (e.g. Russian vs US).
	// ---------------------------------------------------------------------
	UINT VkFromEvdevScancode(uint32_t xkbScanCode)
	{
		if (xkbScanCode < 8)
			return 0;
		const uint32_t ev = xkbScanCode - 8;
		switch (ev)
		{
		case KEY_ESC: return VK_ESCAPE;
		case KEY_1: return '1';
		case KEY_2: return '2';
		case KEY_3: return '3';
		case KEY_4: return '4';
		case KEY_5: return '5';
		case KEY_6: return '6';
		case KEY_7: return '7';
		case KEY_8: return '8';
		case KEY_9: return '9';
		case KEY_0: return '0';
		case KEY_MINUS: return VK_OEM_MINUS;
		case KEY_EQUAL: return VK_OEM_PLUS;
		case KEY_BACKSPACE: return VK_BACK;
		case KEY_TAB: return VK_TAB;
		case KEY_Q: return 'Q';
		case KEY_W: return 'W';
		case KEY_E: return 'E';
		case KEY_R: return 'R';
		case KEY_T: return 'T';
		case KEY_Y: return 'Y';
		case KEY_U: return 'U';
		case KEY_I: return 'I';
		case KEY_O: return 'O';
		case KEY_P: return 'P';
		case KEY_LEFTBRACE: return VK_OEM_4;
		case KEY_RIGHTBRACE: return VK_OEM_6;
		case KEY_ENTER: return VK_RETURN;
		case KEY_LEFTCTRL: return VK_LCONTROL;
		case KEY_A: return 'A';
		case KEY_S: return 'S';
		case KEY_D: return 'D';
		case KEY_F: return 'F';
		case KEY_G: return 'G';
		case KEY_H: return 'H';
		case KEY_J: return 'J';
		case KEY_K: return 'K';
		case KEY_L: return 'L';
		case KEY_SEMICOLON: return VK_OEM_1;
		case KEY_APOSTROPHE: return VK_OEM_7;
		case KEY_GRAVE: return VK_OEM_3;
		case KEY_LEFTSHIFT: return VK_LSHIFT;
		case KEY_BACKSLASH: return VK_OEM_5;
		case KEY_Z: return 'Z';
		case KEY_X: return 'X';
		case KEY_C: return 'C';
		case KEY_V: return 'V';
		case KEY_B: return 'B';
		case KEY_N: return 'N';
		case KEY_M: return 'M';
		case KEY_COMMA: return VK_OEM_COMMA;
		case KEY_DOT: return VK_OEM_PERIOD;
		case KEY_SLASH: return VK_OEM_2;
		case KEY_RIGHTSHIFT: return VK_RSHIFT;
		case KEY_KPASTERISK: return VK_MULTIPLY;
		case KEY_LEFTALT: return VK_LMENU;
		case KEY_SPACE: return VK_SPACE;
		case KEY_CAPSLOCK: return VK_CAPITAL;
		case KEY_F1: return VK_F1;
		case KEY_F2: return VK_F2;
		case KEY_F3: return VK_F3;
		case KEY_F4: return VK_F4;
		case KEY_F5: return VK_F5;
		case KEY_F6: return VK_F6;
		case KEY_F7: return VK_F7;
		case KEY_F8: return VK_F8;
		case KEY_F9: return VK_F9;
		case KEY_F10: return VK_F10;
		case KEY_NUMLOCK: return VK_NUMLOCK;
		case KEY_SCROLLLOCK: return VK_SCROLL;
		case KEY_KP7: return VK_NUMPAD7;
		case KEY_KP8: return VK_NUMPAD8;
		case KEY_KP9: return VK_NUMPAD9;
		case KEY_KPMINUS: return VK_SUBTRACT;
		case KEY_KP4: return VK_NUMPAD4;
		case KEY_KP5: return VK_NUMPAD5;
		case KEY_KP6: return VK_NUMPAD6;
		case KEY_KPPLUS: return VK_ADD;
		case KEY_KP1: return VK_NUMPAD1;
		case KEY_KP2: return VK_NUMPAD2;
		case KEY_KP3: return VK_NUMPAD3;
		case KEY_KP0: return VK_NUMPAD0;
		case KEY_KPDOT: return VK_DECIMAL;
		case KEY_F11: return VK_F11;
		case KEY_F12: return VK_F12;
		case KEY_KPENTER: return VK_RETURN;
		case KEY_RIGHTCTRL: return VK_RCONTROL;
		case KEY_KPSLASH: return VK_DIVIDE;
		case KEY_SYSRQ: return VK_SNAPSHOT;
		case KEY_RIGHTALT: return VK_RMENU;
		case KEY_HOME: return VK_HOME;
		case KEY_UP: return VK_UP;
		case KEY_PAGEUP: return VK_PRIOR;
		case KEY_LEFT: return VK_LEFT;
		case KEY_RIGHT: return VK_RIGHT;
		case KEY_END: return VK_END;
		case KEY_DOWN: return VK_DOWN;
		case KEY_PAGEDOWN: return VK_NEXT;
		case KEY_INSERT: return VK_INSERT;
		case KEY_DELETE: return VK_DELETE;
		case KEY_PAUSE: return VK_PAUSE;
		case KEY_LEFTMETA: return VK_LWIN;
		case KEY_RIGHTMETA: return VK_RWIN;
		default: return 0;
		}
	}

	UINT VkFromKeyEvent(const QKeyEvent* ev)
	{
		if (!ev)
			return 0;
		// Prefer physical XKB scancode so Russian/non-Latin layouts map identically to Windows VK codes.
		if (const UINT scanVk = VkFromEvdevScancode(ev->nativeScanCode()))
			return scanVk;

		const int key = ev->key();
		if (key >= Qt::Key_A && key <= Qt::Key_Z)
			return static_cast<UINT>('A' + (key - Qt::Key_A));
		if (key >= Qt::Key_0 && key <= Qt::Key_9)
		{
			if (ev->modifiers() & Qt::KeypadModifier)
				return VK_NUMPAD0 + static_cast<UINT>(key - Qt::Key_0);
			return static_cast<UINT>('0' + (key - Qt::Key_0));
		}
		if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
			return VK_F1 + static_cast<UINT>(key - Qt::Key_F1);

		switch (key)
		{
		case Qt::Key_Escape: return VK_ESCAPE;
		case Qt::Key_Return:
		case Qt::Key_Enter: return VK_RETURN;
		case Qt::Key_Backspace: return VK_BACK;
		case Qt::Key_Tab: return VK_TAB;
		case Qt::Key_Space: return VK_SPACE;
		case Qt::Key_Up: return VK_UP;
		case Qt::Key_Down: return VK_DOWN;
		case Qt::Key_Left: return VK_LEFT;
		case Qt::Key_Right: return VK_RIGHT;
		case Qt::Key_Home: return VK_HOME;
		case Qt::Key_End: return VK_END;
		case Qt::Key_PageUp: return VK_PRIOR;
		case Qt::Key_PageDown: return VK_NEXT;
		case Qt::Key_Insert: return VK_INSERT;
		case Qt::Key_Delete: return VK_DELETE;
		case Qt::Key_Shift: return VK_LSHIFT;
		case Qt::Key_Control: return VK_LCONTROL;
		case Qt::Key_Alt: return VK_LMENU;
		case Qt::Key_Meta: return VK_LWIN;
		case Qt::Key_BracketLeft:
		case Qt::Key_BraceLeft: return VK_OEM_4;
		case Qt::Key_BracketRight:
		case Qt::Key_BraceRight: return VK_OEM_6;
		case Qt::Key_Semicolon:
		case Qt::Key_Colon: return VK_OEM_1;
		case Qt::Key_Equal:
		case Qt::Key_Plus: return VK_OEM_PLUS;
		case Qt::Key_Comma:
		case Qt::Key_Less: return VK_OEM_COMMA;
		case Qt::Key_Minus:
		case Qt::Key_Underscore: return VK_OEM_MINUS;
		case Qt::Key_Period:
		case Qt::Key_Greater: return VK_OEM_PERIOD;
		case Qt::Key_Slash:
		case Qt::Key_Question: return VK_OEM_2;
		case Qt::Key_QuoteLeft:
		case Qt::Key_AsciiTilde: return VK_OEM_3;
		case Qt::Key_Backslash:
		case Qt::Key_Bar: return VK_OEM_5;
		case Qt::Key_Apostrophe:
		case Qt::Key_QuoteDbl: return VK_OEM_7;
		default: return 0;
		}
	}

	UINT ModifiersFromQt(Qt::KeyboardModifiers mods)
	{
		UINT out = 0;
		if (mods & Qt::ControlModifier) out |= MOD_CONTROL;
		if (mods & Qt::AltModifier) out |= MOD_ALT;
		if (mods & Qt::ShiftModifier) out |= MOD_SHIFT;
		if (mods & Qt::MetaModifier) out |= MOD_WIN;
		return out;
	}

	int EvdevKeyFromVk(UINT vk)
	{
		switch (vk)
		{
		case VK_LSHIFT: return KEY_LEFTSHIFT;
		case VK_RSHIFT: return KEY_RIGHTSHIFT;
		case VK_SHIFT: return KEY_LEFTSHIFT;
		case VK_LCONTROL: return KEY_LEFTCTRL;
		case VK_RCONTROL: return KEY_RIGHTCTRL;
		case VK_CONTROL: return KEY_LEFTCTRL;
		case VK_LMENU: return KEY_LEFTALT;
		case VK_RMENU: return KEY_RIGHTALT;
		case VK_MENU: return KEY_LEFTALT;
		case VK_SPACE: return KEY_SPACE;
		case VK_TAB: return KEY_TAB;
		case VK_RETURN: return KEY_ENTER;
		case VK_ESCAPE: return KEY_ESC;
		case VK_BACK: return KEY_BACKSPACE;
		case VK_UP: return KEY_UP;
		case VK_DOWN: return KEY_DOWN;
		case VK_LEFT: return KEY_LEFT;
		case VK_RIGHT: return KEY_RIGHT;
		case VK_OEM_4: return KEY_LEFTBRACE;
		case VK_OEM_6: return KEY_RIGHTBRACE;
		case 'A': return KEY_A;
		case 'B': return KEY_B;
		case 'C': return KEY_C;
		case 'D': return KEY_D;
		case 'E': return KEY_E;
		case 'F': return KEY_F;
		case 'G': return KEY_G;
		case 'H': return KEY_H;
		case 'I': return KEY_I;
		case 'J': return KEY_J;
		case 'K': return KEY_K;
		case 'L': return KEY_L;
		case 'M': return KEY_M;
		case 'N': return KEY_N;
		case 'O': return KEY_O;
		case 'P': return KEY_P;
		case 'Q': return KEY_Q;
		case 'R': return KEY_R;
		case 'S': return KEY_S;
		case 'T': return KEY_T;
		case 'U': return KEY_U;
		case 'V': return KEY_V;
		case 'W': return KEY_W;
		case 'X': return KEY_X;
		case 'Y': return KEY_Y;
		case 'Z': return KEY_Z;
		case '0': return KEY_0;
		case '1': return KEY_1;
		case '2': return KEY_2;
		case '3': return KEY_3;
		case '4': return KEY_4;
		case '5': return KEY_5;
		case '6': return KEY_6;
		case '7': return KEY_7;
		case '8': return KEY_8;
		case '9': return KEY_9;
		default:
			if (vk >= VK_F1 && vk <= VK_F10)
				return KEY_F1 + static_cast<int>(vk - VK_F1);
			if (vk == VK_F11) return KEY_F11;
			if (vk == VK_F12) return KEY_F12;
			return -1;
		}
	}

#ifdef HAVE_X11
	KeySym KeySymFromVk(UINT vk)
	{
		if (vk >= 'A' && vk <= 'Z')
			return XK_a + (vk - 'A');
		if (vk >= '0' && vk <= '9')
			return XK_0 + (vk - '0');
		if (vk >= VK_F1 && vk <= VK_F12)
			return XK_F1 + (vk - VK_F1);
		if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
			return XK_KP_0 + (vk - VK_NUMPAD0);
		switch (vk)
		{
		case VK_BACK: return XK_BackSpace;
		case VK_TAB: return XK_Tab;
		case VK_RETURN: return XK_Return;
		case VK_ESCAPE: return XK_Escape;
		case VK_SPACE: return XK_space;
		case VK_PRIOR: return XK_Page_Up;
		case VK_NEXT: return XK_Page_Down;
		case VK_END: return XK_End;
		case VK_HOME: return XK_Home;
		case VK_LEFT: return XK_Left;
		case VK_UP: return XK_Up;
		case VK_RIGHT: return XK_Right;
		case VK_DOWN: return XK_Down;
		case VK_INSERT: return XK_Insert;
		case VK_DELETE: return XK_Delete;
		case VK_LSHIFT: case VK_SHIFT: return XK_Shift_L;
		case VK_RSHIFT: return XK_Shift_R;
		case VK_LCONTROL: case VK_CONTROL: return XK_Control_L;
		case VK_RCONTROL: return XK_Control_R;
		case VK_LMENU: case VK_MENU: return XK_Alt_L;
		case VK_RMENU: return XK_Alt_R;
		case VK_LWIN: return XK_Super_L;
		case VK_RWIN: return XK_Super_R;
		case VK_OEM_1: return XK_semicolon;
		case VK_OEM_PLUS: return XK_equal;
		case VK_OEM_COMMA: return XK_comma;
		case VK_OEM_MINUS: return XK_minus;
		case VK_OEM_PERIOD: return XK_period;
		case VK_OEM_2: return XK_slash;
		case VK_OEM_3: return XK_grave;
		case VK_OEM_4: return XK_bracketleft;
		case VK_OEM_5: return XK_backslash;
		case VK_OEM_6: return XK_bracketright;
		case VK_OEM_7: return XK_apostrophe;
		default: return NoSymbol;
		}
	}

	Display* g_x11Display = nullptr;
	::Window g_savedX11ActiveWindow = 0;

	Display* EnsureX11Display()
	{
		if (!IsX11Session())
			return nullptr;
		if (!g_x11Display)
			g_x11Display = XOpenDisplay(nullptr);
		return g_x11Display;
	}

	void SaveX11ActiveWindow(WId ownWinId)
	{
		Display* dpy = EnsureX11Display();
		if (!dpy)
			return;
		Atom activeAtom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
		if (!activeAtom)
			return;
		Atom actualType = 0;
		int actualFormat = 0;
		unsigned long nItems = 0, bytesAfter = 0;
		unsigned char* prop = nullptr;
		if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), activeAtom, 0, 1, False,
				XA_WINDOW, &actualType, &actualFormat, &nItems, &bytesAfter, &prop) == Success && prop)
		{
			if (nItems >= 1)
			{
				const ::Window active = *reinterpret_cast<::Window*>(prop);
				if (active && active != static_cast<::Window>(ownWinId))
					g_savedX11ActiveWindow = active;
			}
			XFree(prop);
		}
	}

	void RestoreX11ActiveWindow()
	{
		Display* dpy = EnsureX11Display();
		if (!dpy || !g_savedX11ActiveWindow)
			return;
		Atom activeAtom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
		if (!activeAtom)
			return;
		XEvent ev{};
		ev.xclient.type = ClientMessage;
		ev.xclient.window = g_savedX11ActiveWindow;
		ev.xclient.message_type = activeAtom;
		ev.xclient.format = 32;
		ev.xclient.data.l[0] = 1; // source: application
		ev.xclient.data.l[1] = CurrentTime;
		XSendEvent(dpy, DefaultRootWindow(dpy), False,
			SubstructureRedirectMask | SubstructureNotifyMask, &ev);
		XFlush(dpy);
	}

	class X11HotkeyFilter : public QAbstractNativeEventFilter
	{
	public:
		bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr*) override
		{
			if (!active_ || eventType != "xcb_generic_event_t")
				return false;
			auto* ev = static_cast<xcb_generic_event_t*>(message);
			if ((ev->response_type & ~0x80) != XCB_KEY_PRESS)
				return false;
			auto* kp = reinterpret_cast<xcb_key_press_event_t*>(ev);
			const uint16_t cleanState = kp->state & (XCB_MOD_MASK_SHIFT | XCB_MOD_MASK_CONTROL |
				XCB_MOD_MASK_1 | XCB_MOD_MASK_4);
			if (kp->detail == keycode_ && cleanState == xcbMods_)
			{
				if (g_cb.onGlobalToggle)
					g_cb.onGlobalToggle();
				return true;
			}
			return false;
		}

		bool registerKey(UINT modifiers, UINT vk)
		{
			unregisterKey();
			Display* dpy = EnsureX11Display();
			if (!dpy)
				return false;
			const KeySym sym = KeySymFromVk(vk);
			if (sym == NoSymbol)
				return false;
			const KeyCode kc = XKeysymToKeycode(dpy, sym);
			if (kc == 0)
				return false;

			unsigned int xMods = 0;
			uint16_t xcbM = 0;
			if (modifiers & MOD_SHIFT) { xMods |= ShiftMask; xcbM |= XCB_MOD_MASK_SHIFT; }
			if (modifiers & MOD_CONTROL) { xMods |= ControlMask; xcbM |= XCB_MOD_MASK_CONTROL; }
			if (modifiers & MOD_ALT) { xMods |= Mod1Mask; xcbM |= XCB_MOD_MASK_1; }
			if (modifiers & MOD_WIN) { xMods |= Mod4Mask; xcbM |= XCB_MOD_MASK_4; }

			// Grab with and without CapsLock (LockMask) / NumLock (Mod2Mask).
			const unsigned int lockMasks[4] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
			::Window root = DefaultRootWindow(dpy);
			for (unsigned int lm : lockMasks)
				XGrabKey(dpy, kc, xMods | lm, root, False, GrabModeAsync, GrabModeAsync);
			XSync(dpy, False);

			keycode_ = kc;
			xMods_ = xMods;
			xcbMods_ = xcbM;
			active_ = true;
			return true;
		}

		void unregisterKey()
		{
			if (!active_)
				return;
			Display* dpy = EnsureX11Display();
			if (dpy)
			{
				const unsigned int lockMasks[4] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
				::Window root = DefaultRootWindow(dpy);
				for (unsigned int lm : lockMasks)
					XUngrabKey(dpy, keycode_, xMods_ | lm, root);
				XSync(dpy, False);
			}
			active_ = false;
			keycode_ = 0;
			xMods_ = 0;
			xcbMods_ = 0;
		}

	private:
		bool active_ = false;
		KeyCode keycode_ = 0;
		unsigned int xMods_ = 0;
		uint16_t xcbMods_ = 0;
	};

	std::unique_ptr<X11HotkeyFilter> g_x11HotkeyFilter;
#endif

	// ---------------------------------------------------------------------
	// Overlay & Sneak Peek Qt Widgets
	// ---------------------------------------------------------------------
	class OverlayWidget : public QWidget
	{
	public:
		OverlayWidget(int width, int height, int cornerRadius)
			: QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool),
			  cornerRadius_(cornerRadius)
		{
			setAttribute(Qt::WA_TranslucentBackground, true);
			setAttribute(Qt::WA_NoSystemBackground, true);
			setAttribute(Qt::WA_QuitOnClose, false);
			setMouseTracking(true);
			setFocusPolicy(Qt::StrongFocus);
			setWindowTitle(QStringLiteral("LEGO Dimensions Toypad Picker"));
			resize(width, height);
			setFixedSize(width, height);
		}

		void setCornerRadius(int r) { cornerRadius_ = r; }

		void setLayerShellPosition(bool centered, int leftMargin, int topMargin, QScreen* targetScreen)
		{
#ifdef HAVE_LAYERSHELLQT
			if (!IsWaylandSession())
				return;
			winId();
			if (QWindow* win = windowHandle())
			{
				if (auto* lsw = LayerShellQt::Window::get(win))
				{
					lsw->setLayer(LayerShellQt::Window::LayerOverlay);
					lsw->setScope(QStringLiteral("legotoypad-overlay"));
					lsw->setExclusiveZone(-1);
					lsw->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
					lsw->setActivateOnShow(true);
					lsw->setDesiredSize(size());
					if (centered)
					{
						lsw->setAnchors(LayerShellQt::Window::AnchorNone);
						lsw->setMargins(QMargins(0, 0, 0, 0));
						if (targetScreen)
							lsw->setScreen(targetScreen);
						else
							lsw->setWantsToBeOnActiveScreen(true);
					}
					else
					{
						lsw->setAnchors(
							LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop) |
							LayerShellQt::Window::AnchorLeft);
						lsw->setMargins(QMargins(std::max(0, leftMargin), std::max(0, topMargin), 0, 0));
						if (targetScreen)
							lsw->setScreen(targetScreen);
					}
					waylandCentered_ = centered;
					waylandMarginX_ = std::max(0, leftMargin);
					waylandMarginY_ = std::max(0, topMargin);
				}
			}
#else
			(void)centered;
			(void)leftMargin;
			(void)topMargin;
			(void)targetScreen;
#endif
		}

		void renderNow()
		{
			if (!g_cb.onPaintMain)
				return;
			const int w = width();
			const int h = height();
			if (w <= 0 || h <= 0)
				return;
			if (frame_.width() != w || frame_.height() != h)
				frame_ = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
			frame_.fill(Qt::transparent);
			uint8_t alpha = 255;
			g_cb.onPaintMain(frame_.bits(), w, h, alpha);
			frameAlpha_ = alpha;
			update();
		}

	protected:
		void paintEvent(QPaintEvent*) override
		{
			if (frame_.width() != width() || frame_.height() != height())
				renderNow();
			if (frame_.isNull())
				return;
			QPainter p(this);
			p.setCompositionMode(QPainter::CompositionMode_Source);
			p.fillRect(rect(), Qt::transparent);
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
			p.setRenderHint(QPainter::Antialiasing, true);
			if (cornerRadius_ > 0)
			{
				QPainterPath clip;
				clip.addRoundedRect(QRectF(rect()), cornerRadius_, cornerRadius_);
				p.setClipPath(clip);
			}
			p.setOpacity(static_cast<qreal>(frameAlpha_) / 255.0);
			p.drawImage(0, 0, frame_);
		}

		void keyPressEvent(QKeyEvent* ev) override
		{
			if (g_cb.onKeyDown)
			{
				const UINT vk = VkFromKeyEvent(ev);
				if (vk != 0)
					g_cb.onKeyDown(vk, ModifiersFromQt(ev->modifiers()), ev->isAutoRepeat());
			}
			ev->accept();
		}

		void keyReleaseEvent(QKeyEvent* ev) override
		{
			if (!ev->isAutoRepeat() && g_cb.onKeyUp)
			{
				const UINT vk = VkFromKeyEvent(ev);
				if (vk != 0)
					g_cb.onKeyUp(vk);
			}
			ev->accept();
		}

		void mousePressEvent(QMouseEvent* ev) override
		{
			if (ev->button() == Qt::LeftButton)
			{
				const QPoint local = ev->position().toPoint();
				const QPoint global = ev->globalPosition().toPoint();
				const int actionIdx = g_cb.actionIndexAt ? g_cb.actionIndexAt(local.x(), local.y()) : -1;
				if (actionIdx < 0 && g_cb.isDraggable && g_cb.isDraggable())
				{
					dragging_ = true;
					dragLocalStart_ = local;
					dragGlobalStart_ = global;
					dragWinStart_ = pos();
#ifdef HAVE_LAYERSHELLQT
					if (IsWaylandSession() && waylandCentered_)
					{
						if (QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen())
						{
							const QRect g = scr->geometry();
							waylandMarginX_ = std::max(0, (g.width() - width()) / 2);
							waylandMarginY_ = std::max(0, (g.height() - height()) / 2);
						}
					}
					dragWaylandStartX_ = waylandMarginX_;
					dragWaylandStartY_ = waylandMarginY_;
#endif
					setCursor(Qt::SizeAllCursor);
				}
				if (g_cb.onMousePress)
					g_cb.onMousePress(local.x(), local.y(), global.x(), global.y());
			}
			ev->accept();
		}

		void mouseMoveEvent(QMouseEvent* ev) override
		{
			const QPoint local = ev->position().toPoint();
			const QPoint global = ev->globalPosition().toPoint();
			if (dragging_)
			{
				if (IsWaylandSession())
				{
#ifdef HAVE_LAYERSHELLQT
					const QPoint delta = local - dragLocalStart_;
					const int nx = std::max(0, waylandMarginX_ + delta.x());
					const int ny = std::max(0, waylandMarginY_ + delta.y());
					setLayerShellPosition(false, nx, ny, screen());
#endif
				}
				else
				{
					const QPoint delta = global - dragGlobalStart_;
					move(dragWinStart_ + delta);
				}
				ev->accept();
				return;
			}
			if (g_cb.isDraggable && g_cb.isDraggable())
			{
				const int actionIdx = g_cb.actionIndexAt ? g_cb.actionIndexAt(local.x(), local.y()) : -1;
				setCursor(actionIdx < 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
			}
			else
			{
				setCursor(Qt::ArrowCursor);
			}
			if (g_cb.onMouseMove)
				g_cb.onMouseMove(local.x(), local.y(), global.x(), global.y());
			ev->accept();
		}

		void mouseReleaseEvent(QMouseEvent* ev) override
		{
			if (ev->button() == Qt::LeftButton)
			{
				const QPoint local = ev->position().toPoint();
				const QPoint global = ev->globalPosition().toPoint();
				if (dragging_)
				{
					dragging_ = false;
					setCursor(Qt::ArrowCursor);
					if (g_cb.onWindowDraggedTo)
					{
						if (IsWaylandSession())
						{
							const QRect sg = (screen() ? screen() : QGuiApplication::primaryScreen())->geometry();
							g_cb.onWindowDraggedTo(sg.left() + waylandMarginX_, sg.top() + waylandMarginY_);
						}
						else
						{
							g_cb.onWindowDraggedTo(x(), y());
						}
					}
					ev->accept();
					return;
				}
				if (g_cb.onMouseRelease)
					g_cb.onMouseRelease(local.x(), local.y(), global.x(), global.y());
			}
			ev->accept();
		}

		void leaveEvent(QEvent*) override
		{
			if (g_cb.onMouseLeave)
				g_cb.onMouseLeave();
		}

		void changeEvent(QEvent* ev) override
		{
			if (ev->type() == QEvent::ActivationChange && !isActiveWindow() && isVisible())
			{
				if (g_cb.onFocusLost)
					g_cb.onFocusLost();
			}
			QWidget::changeEvent(ev);
		}

	private:
		QImage frame_;
		uint8_t frameAlpha_ = 255;
		int cornerRadius_ = 20;
		bool dragging_ = false;
		QPoint dragLocalStart_;
		QPoint dragGlobalStart_;
		QPoint dragWinStart_;
		bool waylandCentered_ = true;
		int waylandMarginX_ = 0;
		int waylandMarginY_ = 0;
		int dragWaylandStartX_ = 0;
		int dragWaylandStartY_ = 0;
	};

	class PeekWidget : public QWidget
	{
	public:
		PeekWidget()
			: QWidget(nullptr,
				Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool |
				Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus)
		{
			setAttribute(Qt::WA_TranslucentBackground, true);
			setAttribute(Qt::WA_NoSystemBackground, true);
			setAttribute(Qt::WA_ShowWithoutActivating, true);
			setAttribute(Qt::WA_TransparentForMouseEvents, true);
			setAttribute(Qt::WA_QuitOnClose, false);
			setFocusPolicy(Qt::NoFocus);
			setWindowTitle(QStringLiteral("LEGO Dimensions Toypad Sneak Peek"));
			resize(16, 16);
		}

		void configureOverlayForScreen(QScreen* scr)
		{
			if (!scr)
				scr = QGuiApplication::primaryScreen();
			if (!scr)
				return;
			const QRect geo = scr->geometry();
			setGeometry(geo);
#ifdef HAVE_LAYERSHELLQT
			if (IsWaylandSession())
			{
				winId();
				if (QWindow* win = windowHandle())
				{
					if (auto* lsw = LayerShellQt::Window::get(win))
					{
						lsw->setLayer(LayerShellQt::Window::LayerOverlay);
						lsw->setScope(QStringLiteral("legotoypad-peek"));
						lsw->setAnchors(
							LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop) |
							LayerShellQt::Window::AnchorBottom |
							LayerShellQt::Window::AnchorLeft |
							LayerShellQt::Window::AnchorRight);
						lsw->setDesiredSize(QSize(0, 0));
						lsw->setMargins(QMargins(0, 0, 0, 0));
						lsw->setExclusiveZone(-1);
						lsw->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
						lsw->setActivateOnShow(false);
						lsw->setWantsToBeOnActiveScreen(true);
					}
				}
			}
#endif
#ifdef HAVE_X11
			if (IsX11Session())
			{
				winId();
				if (Display* dpy = EnsureX11Display())
				{
					XShapeCombineRectangles(dpy, static_cast<::Window>(winId()),
						ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
					XFlush(dpy);
				}
			}
#endif
		}

		void renderNow()
		{
			if (!g_cb.onPaintPeek)
				return;
			const int w = width();
			const int h = height();
			if (w <= 0 || h <= 0)
				return;
			if (frame_.width() != w || frame_.height() != h)
				frame_ = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
			frame_.fill(Qt::transparent);
			uint8_t alpha = 255;
			g_cb.onPaintPeek(frame_.bits(), w, h, alpha);
			frameAlpha_ = alpha;
			update();
		}

	protected:
		void resizeEvent(QResizeEvent* ev) override
		{
			QWidget::resizeEvent(ev);
			if (isVisible() && width() > 0 && height() > 0 &&
				(frame_.width() != width() || frame_.height() != height()))
			{
				renderNow();
			}
		}

		void paintEvent(QPaintEvent*) override
		{
			if (width() > 0 && height() > 0 &&
				(frame_.width() != width() || frame_.height() != height()))
			{
				renderNow();
			}
			if (frame_.isNull())
				return;
			QPainter p(this);
			p.setCompositionMode(QPainter::CompositionMode_Source);
			p.fillRect(rect(), Qt::transparent);
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
			p.setOpacity(static_cast<qreal>(frameAlpha_) / 255.0);
			p.drawImage(0, 0, frame_);
		}

	private:
		QImage frame_;
		uint8_t frameAlpha_ = 255;
	};

	OverlayWidget* g_overlayWidget = nullptr;
	PeekWidget* g_peekWidget = nullptr;
	LinuxWindow g_mainHandle{};
	LinuxWindow g_peekHandle{};

	std::unique_ptr<QSystemTrayIcon> g_trayIcon;
	std::unique_ptr<QMenu> g_trayMenu;
	QAction* g_trayToggleAction = nullptr;
	QAction* g_trayWebAction = nullptr;

	std::unique_ptr<PortalGlobalShortcuts> g_portalShortcuts;

	// Single-instance lock & UNIX IPC control sockets:
	// 1) $XDG_RUNTIME_DIR/legotoypad.sock (CLI control: --toggle/--show/--quick/--hide/--quit)
	// 2) /tmp/lego_toypad_ui.sock (native lego-dimensions-pc IPC: "SHOW\n" / "QUICK\n")
	int g_lockFd = -1;
	int g_ipcServerFd = -1;
	int g_portIpcServerFd = -1;
	std::unique_ptr<QSocketNotifier> g_ipcNotifier;
	std::unique_ptr<QSocketNotifier> g_portIpcNotifier;
	std::string g_ipcSocketPath;
	constexpr const char* kPortIpcSocketPath = "/tmp/lego_toypad_ui.sock";
	constexpr const char* kInputActiveFlagPath = "/tmp/lego_toypad_input_active";
	bool g_lastInputOwnership = false;

	// Self-pipe for clean SIGINT/SIGTERM shutdown on the Qt event loop
	int g_signalPipe[2] = {-1, -1};
	std::unique_ptr<QSocketNotifier> g_signalNotifier;

	void PosixTerminationHandler(int)
	{
		if (g_signalPipe[1] >= 0)
		{
			const char b = 1;
			const ssize_t ignored = ::write(g_signalPipe[1], &b, 1);
			(void)ignored;
		}
	}

	std::string RuntimeDir()
	{
		if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg)
			return std::string(xdg);
		return "/tmp";
	}

	void HandleIpcConnectionOn(int serverFd)
	{
		if (serverFd < 0)
			return;
		const int client = ::accept(serverFd, nullptr, nullptr);
		if (client < 0)
			return;
		char buf[64]{};
		const ssize_t n = ::read(client, buf, sizeof(buf) - 1);
		::close(client);
		if (n <= 0)
			return;
		std::string cmd;
		cmd.reserve(static_cast<size_t>(n));
		for (ssize_t i = 0; i < n; ++i)
		{
			const unsigned char c = static_cast<unsigned char>(buf[i]);
			if (c == '\r' || c == '\n' || c == ' ' || c == '\t')
				break;
			cmd.push_back(static_cast<char>(std::tolower(c)));
		}
		if (cmd == "quick")
		{
			if (g_cb.onPortOpenRequest)
				g_cb.onPortOpenRequest(true);
		}
		else if (cmd == "show")
		{
			if (g_cb.onPortOpenRequest)
				g_cb.onPortOpenRequest(false);
			else if (g_cb.isOverlayVisible && !g_cb.isOverlayVisible() && g_cb.onGlobalToggle)
				g_cb.onGlobalToggle();
		}
		else if (cmd == "toggle")
		{
			if (g_cb.onGlobalToggle)
				g_cb.onGlobalToggle();
		}
		else if (cmd == "hide")
		{
			if (g_cb.isOverlayVisible && g_cb.isOverlayVisible() && g_cb.onGlobalToggle)
				g_cb.onGlobalToggle();
		}
		else if (cmd == "quit")
		{
			if (g_cb.onTrayExit)
				g_cb.onTrayExit();
		}
	}

	int OpenUnixIpcServer(const std::string& path)
	{
		::unlink(path.c_str());
		const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
		if (fd < 0)
			return -1;
		sockaddr_un addr{};
		addr.sun_family = AF_UNIX;
		std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
		if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 &&
			::listen(fd, 8) == 0)
		{
			return fd;
		}
		::close(fd);
		return -1;
	}

	// SDL2 Audio playback state
	std::mutex g_audioMutex;
	SDL_AudioDeviceID g_audioDevice = 0;
	SDL_AudioSpec g_audioSpec{};
	bool g_audioInitAttempted = false;

	bool EnsureAudioDevice(const SDL_AudioSpec& desired)
	{
		if (g_audioDevice != 0)
			return true;
		if (!g_audioInitAttempted)
		{
			g_audioInitAttempted = true;
			if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0)
				SDL_InitSubSystem(SDL_INIT_AUDIO);
		}
		SDL_AudioSpec obtained{};
		g_audioDevice = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, SDL_AUDIO_ALLOW_ANY_CHANGE);
		if (g_audioDevice == 0)
			return false;
		g_audioSpec = obtained;
		SDL_PauseAudioDevice(g_audioDevice, 0);
		return true;
	}

	QScreen* ActiveScreen()
	{
		if (QScreen* underCursor = QGuiApplication::screenAt(QCursor::pos()))
			return underCursor;
		return QGuiApplication::primaryScreen();
	}

	void UpdateTrayMenuLabels()
	{
		if (g_trayToggleAction && g_cb.isOverlayVisible)
			g_trayToggleAction->setText(g_cb.isOverlayVisible()
				? QStringLiteral("Hide overlay") : QStringLiteral("Show overlay"));
		if (g_trayWebAction && g_cb.isWebEnabled)
			g_trayWebAction->setText(g_cb.isWebEnabled()
				? QStringLiteral("Copy web remote address")
				: QStringLiteral("Web remote address (disabled)"));
	}

	bool HasVirtualIfaceMarker(const std::string& name)
	{
		std::string lower;
		lower.reserve(name.size());
		for (unsigned char c : name)
			lower.push_back(static_cast<char>(std::tolower(c)));
		static constexpr const char* kMarkers[] = {
			"docker", "veth", "virbr", "br-", "vbox", "vmnet", "tailscale",
			"zt", "wg", "tun", "tap", "vpn", "ppp", "lo", "ham", "proton",
			"nord", "mullvad", "surfshark", "cni", "flannel", "kube", "podman",
		};
		for (const char* m : kMarkers)
		{
			if (lower.find(m) != std::string::npos)
				return true;
		}
		return false;
	}

	std::vector<std::string> DefaultRouteInterfaces()
	{
		std::vector<std::string> ifaces;
		std::ifstream in("/proc/net/route");
		if (!in)
			return ifaces;
		std::string line;
		std::getline(in, line); // header
		while (std::getline(in, line))
		{
			std::istringstream iss(line);
			std::string iface, dest;
			if (iss >> iface >> dest)
			{
				if (dest == "00000000")
					ifaces.push_back(iface);
			}
		}
		return ifaces;
	}

	bool IsWirelessInterface(const std::string& iface)
	{
		std::error_code ec;
		return std::filesystem::exists("/sys/class/net/" + iface + "/wireless", ec);
	}
}  // namespace

// ---------------------------------------------------------------------
// XDG Desktop Portal GlobalShortcuts (Wayland)
// ---------------------------------------------------------------------

PortalGlobalShortcuts::PortalGlobalShortcuts(std::function<void()> onToggle, QObject* parent)
	: QObject(parent), onToggle_(std::move(onToggle))
{
	qDBusRegisterMetaType<PortalShortcut>();
	qDBusRegisterMetaType<PortalShortcutList>();

	QDBusConnection bus = QDBusConnection::sessionBus();
	if (!bus.isConnected())
		return;

	QDBusInterface iface(
		QStringLiteral("org.freedesktop.portal.Desktop"),
		QStringLiteral("/org/freedesktop/portal/desktop"),
		QStringLiteral("org.freedesktop.portal.GlobalShortcuts"),
		bus);
	if (!iface.isValid())
		return;

	available_ = true;
	bus.connect(
		QStringLiteral("org.freedesktop.portal.Desktop"),
		QStringLiteral("/org/freedesktop/portal/desktop"),
		QStringLiteral("org.freedesktop.portal.GlobalShortcuts"),
		QStringLiteral("Activated"),
		this,
		SLOT(onActivated(QDBusObjectPath,QString,qulonglong,QVariantMap)));
}

PortalGlobalShortcuts::~PortalGlobalShortcuts()
{
	if (!sessionHandle_.isEmpty())
	{
		QDBusMessage closeMsg = QDBusMessage::createMethodCall(
			QStringLiteral("org.freedesktop.portal.Desktop"),
			sessionHandle_,
			QStringLiteral("org.freedesktop.portal.Session"),
			QStringLiteral("Close"));
		QDBusConnection::sessionBus().asyncCall(closeMsg);
	}
}

QString PortalGlobalShortcuts::formatTrigger(UINT modifiers, UINT vk)
{
	QStringList parts;
	if (modifiers & MOD_CONTROL) parts << QStringLiteral("CTRL");
	if (modifiers & MOD_ALT) parts << QStringLiteral("ALT");
	if (modifiers & MOD_SHIFT) parts << QStringLiteral("SHIFT");
	if (modifiers & MOD_WIN) parts << QStringLiteral("LOGO");

	QString keyName;
	if (vk >= 'A' && vk <= 'Z')
		keyName = QString(QChar(static_cast<char>('a' + (vk - 'A'))));
	else if (vk >= '0' && vk <= '9')
		keyName = QString(QChar(static_cast<char>(vk)));
	else if (vk >= VK_F1 && vk <= VK_F12)
		keyName = QStringLiteral("F%1").arg(vk - VK_F1 + 1);
	else
	{
		switch (vk)
		{
		case VK_SPACE: keyName = QStringLiteral("space"); break;
		case VK_RETURN: keyName = QStringLiteral("Return"); break;
		case VK_TAB: keyName = QStringLiteral("Tab"); break;
		case VK_OEM_4: keyName = QStringLiteral("bracketleft"); break;
		case VK_OEM_6: keyName = QStringLiteral("bracketright"); break;
		case VK_OEM_MINUS: keyName = QStringLiteral("minus"); break;
		case VK_OEM_PLUS: keyName = QStringLiteral("equal"); break;
		default: break;
		}
	}
	if (keyName.isEmpty())
		return QString();
	parts << keyName;
	return parts.join(QStringLiteral("+"));
}

void PortalGlobalShortcuts::registerShortcut(UINT modifiers, UINT vk)
{
	if (!available_)
		return;
	pendingTrigger_ = formatTrigger(modifiers, vk);
	if (pendingTrigger_.isEmpty())
		return;

	if (sessionReady_)
		bindCurrentShortcut();
	else if (!sessionRequested_)
		createSession();
}

void PortalGlobalShortcuts::createSession()
{
	sessionRequested_ = true;
	QDBusConnection bus = QDBusConnection::sessionBus();
	const QString token = QStringLiteral("legotoypad_sess_%1").arg(static_cast<qulonglong>(::getpid()));
	const QString reqToken = QStringLiteral("legotoypad_req_%1").arg(static_cast<qulonglong>(::getpid()));
	QVariantMap options;
	options.insert(QStringLiteral("handle_token"), reqToken);
	options.insert(QStringLiteral("session_handle_token"), token);

	QDBusMessage call = QDBusMessage::createMethodCall(
		QStringLiteral("org.freedesktop.portal.Desktop"),
		QStringLiteral("/org/freedesktop/portal/desktop"),
		QStringLiteral("org.freedesktop.portal.GlobalShortcuts"),
		QStringLiteral("CreateSession"));
	call << options;

	QDBusPendingReply<QDBusObjectPath> reply = bus.asyncCall(call);
	reply.waitForFinished();
	if (reply.isError())
	{
		available_ = false;
		return;
	}
	const QString reqPath = reply.value().path();
	bus.connect(
		QStringLiteral("org.freedesktop.portal.Desktop"),
		reqPath,
		QStringLiteral("org.freedesktop.portal.Request"),
		QStringLiteral("Response"),
		this,
		SLOT(onCreateSessionResponse(uint,QVariantMap)));
}

void PortalGlobalShortcuts::onCreateSessionResponse(uint response, const QVariantMap& results)
{
	if (response != 0)
		return;
	sessionHandle_ = results.value(QStringLiteral("session_handle")).toString();
	if (sessionHandle_.isEmpty())
		return;
	sessionReady_ = true;
	if (!pendingTrigger_.isEmpty())
		bindCurrentShortcut();
}

void PortalGlobalShortcuts::bindCurrentShortcut()
{
	if (!sessionReady_ || sessionHandle_.isEmpty() || pendingTrigger_.isEmpty())
		return;

	QDBusConnection bus = QDBusConnection::sessionBus();
	static int s_bindCounter = 0;
	const QString reqToken = QStringLiteral("legotoypad_bind_%1_%2")
		.arg(static_cast<qulonglong>(::getpid())).arg(++s_bindCounter);

	PortalShortcutList shortcuts;
	QVariantMap props;
	props.insert(QStringLiteral("description"), QStringLiteral("Toggle LEGO Dimensions Toypad Picker"));
	props.insert(QStringLiteral("preferred_trigger"), pendingTrigger_);
	shortcuts.append(PortalShortcut(QStringLiteral("toggle"), props));

	QVariantMap options;
	options.insert(QStringLiteral("handle_token"), reqToken);

	QDBusMessage call = QDBusMessage::createMethodCall(
		QStringLiteral("org.freedesktop.portal.Desktop"),
		QStringLiteral("/org/freedesktop/portal/desktop"),
		QStringLiteral("org.freedesktop.portal.GlobalShortcuts"),
		QStringLiteral("BindShortcuts"));
	call << QVariant::fromValue(QDBusObjectPath(sessionHandle_))
		 << QVariant::fromValue(shortcuts)
		 << QString()
		 << options;

	QDBusPendingReply<QDBusObjectPath> reply = bus.asyncCall(call);
	reply.waitForFinished();
	if (reply.isError())
		return;
	const QString reqPath = reply.value().path();
	bus.connect(
		QStringLiteral("org.freedesktop.portal.Desktop"),
		reqPath,
		QStringLiteral("org.freedesktop.portal.Request"),
		QStringLiteral("Response"),
		this,
		SLOT(onBindShortcutsResponse(uint,QVariantMap)));
}

void PortalGlobalShortcuts::onBindShortcutsResponse(uint, const QVariantMap&)
{
	// Shortcut registration completed (or user configured it in the portal dialog).
}

void PortalGlobalShortcuts::onActivated(const QDBusObjectPath&, const QString& shortcutId,
	qulonglong, const QVariantMap&)
{
	if (shortcutId == QStringLiteral("toggle") && onToggle_)
		onToggle_();
}

// ---------------------------------------------------------------------
// Public Linux Platform API
// ---------------------------------------------------------------------

bool LinuxInitApplication(int& argc, char** argv)
{
	// Ignore SIGPIPE so disconnected HTTP / emulator sockets never terminate the process.
	std::signal(SIGPIPE, SIG_IGN);

	QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
	g_qtApp = std::make_unique<QApplication>(argc, argv);
	// QApplication sets LC_ALL from the environment; force C numeric locale so
	// snprintf("%.3f") in Web Remote JSON always emits '.' instead of ',' on
	// Russian/European locales.
	std::setlocale(LC_NUMERIC, "C");
	g_qtApp->setApplicationName(QStringLiteral("LegoToypad"));
	g_qtApp->setDesktopFileName(QStringLiteral("legotoypad"));
	g_qtApp->setQuitOnLastWindowClosed(false);

	// Install clean SIGINT/SIGTERM shutdown via self-pipe so desktop logout / Ctrl+C
	// tears down cleanly (stops threads, closes sockets, releases lock file).
	if (::pipe2(g_signalPipe, O_NONBLOCK | O_CLOEXEC) == 0)
	{
		g_signalNotifier = std::make_unique<QSocketNotifier>(g_signalPipe[0], QSocketNotifier::Read);
		QObject::connect(g_signalNotifier.get(), &QSocketNotifier::activated, []() {
			char buf[16];
			while (::read(g_signalPipe[0], buf, sizeof(buf)) > 0) {}
			if (g_cb.onTrayExit)
				g_cb.onTrayExit();
			else if (g_qtApp)
				g_qtApp->quit();
		});
		std::signal(SIGINT, PosixTerminationHandler);
		std::signal(SIGTERM, PosixTerminationHandler);
	}
	// Attach IPC socket notifiers now that QApplication (and its event dispatcher) exists.
	if (g_ipcServerFd >= 0 && !g_ipcNotifier)
	{
		g_ipcNotifier = std::make_unique<QSocketNotifier>(g_ipcServerFd, QSocketNotifier::Read);
		QObject::connect(g_ipcNotifier.get(), &QSocketNotifier::activated, [](QSocketDescriptor, QSocketNotifier::Type) {
			HandleIpcConnectionOn(g_ipcServerFd);
		});
	}
	if (g_portIpcServerFd >= 0 && !g_portIpcNotifier)
	{
		g_portIpcNotifier = std::make_unique<QSocketNotifier>(g_portIpcServerFd, QSocketNotifier::Read);
		QObject::connect(g_portIpcNotifier.get(), &QSocketNotifier::activated, [](QSocketDescriptor, QSocketNotifier::Type) {
			HandleIpcConnectionOn(g_portIpcServerFd);
		});
	}
	return true;
}

bool LinuxAcquireSingleInstance(int argc, char** argv, LinuxCliOptions& optionsOut)
{
	optionsOut = LinuxCliOptions{};
	std::string cliCommand;
	bool sawHiddenFlag = false;
	bool sawPortFlag = false;

	for (int i = 1; i < argc; ++i)
	{
		const std::string arg = argv[i];
		if (arg == "--toggle") cliCommand = "toggle";
		else if (arg == "--show") { cliCommand = "show"; optionsOut.startVisible = true; }
		else if (arg == "--quick") { cliCommand = "quick"; optionsOut.startQuickSwap = true; }
		else if (arg == "--hide") cliCommand = "hide";
		else if (arg == "--quit") cliCommand = "quit";
		else if (arg == "--hidden" || arg == "--background") sawHiddenFlag = true;
		else if (arg == "--port" && i + 1 < argc)
		{
			const long p = std::strtol(argv[++i], nullptr, 10);
			if (p >= 1 && p <= 65535)
				optionsOut.portOverride = static_cast<uint16_t>(p);
			sawPortFlag = true;
		}
		else if (arg == "--parent-pid" && i + 1 < argc)
		{
			const long pid = std::strtol(argv[++i], nullptr, 10);
			if (pid > 1)
				optionsOut.parentPid = static_cast<int>(pid);
		}
		else if (arg == "--root" && i + 1 < argc)
		{
			++i; // accepted for compatibility with lego_dimensions Linux auto-start
		}
	}
	// When lego_dimensions spawns `LegoToypad --port <N>` from RequestToypadCatalog without
	// --hidden/--background, open the overlay visibly right away.
	if (sawPortFlag && !sawHiddenFlag && !optionsOut.startQuickSwap && cliCommand.empty())
		optionsOut.startVisible = true;

	const std::string dir = RuntimeDir();
	const std::string lockPath = dir + "/legotoypad.lock";
	g_ipcSocketPath = dir + "/legotoypad.sock";

	g_lockFd = ::open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
	if (g_lockFd < 0)
		return true;

	if (::flock(g_lockFd, LOCK_EX | LOCK_NB) != 0)
	{
		// Another instance is already running. Forward any explicit CLI command.
		const std::string forwardCmd = !cliCommand.empty() ? cliCommand : (optionsOut.startVisible ? "show" : "");
		if (!forwardCmd.empty())
		{
			for (const std::string& sockPath : {g_ipcSocketPath, std::string(kPortIpcSocketPath)})
			{
				const int sock = ::socket(AF_UNIX, SOCK_STREAM, 0);
				if (sock < 0)
					continue;
				sockaddr_un addr{};
				addr.sun_family = AF_UNIX;
				std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);
				if (::connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0)
				{
					const ssize_t ignored = ::write(sock, forwardCmd.data(), forwardCmd.size());
					(void)ignored;
					::close(sock);
					break;
				}
				::close(sock);
			}
		}
		::close(g_lockFd);
		g_lockFd = -1;
		return false;
	}

	if (cliCommand == "hide" || cliCommand == "quit")
	{
		LinuxReleaseSingleInstance();
		return false;
	}

	g_ipcServerFd = OpenUnixIpcServer(g_ipcSocketPath);
	if (g_ipcSocketPath != kPortIpcSocketPath)
		g_portIpcServerFd = OpenUnixIpcServer(kPortIpcSocketPath);
	return true;
}

void LinuxReleaseSingleInstance()
{
	LinuxSetInputOwnership(false);
	g_signalNotifier.reset();
	if (g_signalPipe[0] >= 0) { ::close(g_signalPipe[0]); g_signalPipe[0] = -1; }
	if (g_signalPipe[1] >= 0) { ::close(g_signalPipe[1]); g_signalPipe[1] = -1; }
	g_ipcNotifier.reset();
	g_portIpcNotifier.reset();
	if (g_ipcServerFd >= 0)
	{
		::close(g_ipcServerFd);
		g_ipcServerFd = -1;
		if (!g_ipcSocketPath.empty())
			::unlink(g_ipcSocketPath.c_str());
	}
	if (g_portIpcServerFd >= 0)
	{
		::close(g_portIpcServerFd);
		g_portIpcServerFd = -1;
		::unlink(kPortIpcSocketPath);
	}
	if (g_lockFd >= 0)
	{
		::flock(g_lockFd, LOCK_UN);
		::close(g_lockFd);
		g_lockFd = -1;
	}
}

void LinuxSetCallbacks(LinuxPlatformCallbacks callbacks)
{
	g_cb = std::move(callbacks);
}

int LinuxRunEventLoop()
{
	return g_qtApp ? g_qtApp->exec() : 1;
}

void LinuxQuitEventLoop()
{
	if (g_qtApp)
		g_qtApp->quit();
}

HWND LinuxCreateMainWindow(int width, int height, int cornerRadius)
{
	g_overlayWidget = new OverlayWidget(width, height, cornerRadius);
	g_mainHandle.widget = g_overlayWidget;
	g_mainHandle.isPeek = false;
	return &g_mainHandle;
}

HWND LinuxCreatePeekWindow()
{
	g_peekWidget = new PeekWidget();
	g_peekHandle.widget = g_peekWidget;
	g_peekHandle.isPeek = true;
	return &g_peekHandle;
}

void LinuxDestroyWindows()
{
	LinuxUnregisterGlobalHotkey();
	g_portalShortcuts.reset();
#ifdef HAVE_X11
	if (g_x11HotkeyFilter && g_qtApp)
		g_qtApp->removeNativeEventFilter(g_x11HotkeyFilter.get());
	g_x11HotkeyFilter.reset();
#endif
	LinuxRemoveTrayIcon();
	LinuxStopAudio();
	{
		std::lock_guard lock(g_audioMutex);
		if (g_audioDevice != 0)
		{
			SDL_CloseAudioDevice(g_audioDevice);
			g_audioDevice = 0;
		}
	}
	delete g_peekWidget;
	g_peekWidget = nullptr;
	g_peekHandle.widget = nullptr;
	delete g_overlayWidget;
	g_overlayWidget = nullptr;
	g_mainHandle.widget = nullptr;
#ifdef HAVE_X11
	if (g_x11Display)
	{
		XCloseDisplay(g_x11Display);
		g_x11Display = nullptr;
	}
#endif
	LinuxReleaseSingleInstance();
}

void LinuxShutdownApplication()
{
	g_qtApp.reset();
}

void LinuxInvalidateMainWindow()
{
	if (g_overlayWidget)
		g_overlayWidget->renderNow();
}

void LinuxRepaintMainWindowNow()
{
	if (g_overlayWidget)
	{
		g_overlayWidget->renderNow();
		g_overlayWidget->repaint();
	}
}

void LinuxPositionMainWindow(int width, int height, bool draggable, bool hasSavedPos, int savedX, int savedY, int cornerRadius)
{
	if (!g_overlayWidget)
		return;
	g_overlayWidget->setCornerRadius(cornerRadius);
	g_overlayWidget->setFixedSize(width, height);
	g_overlayWidget->resize(width, height);

	QScreen* targetScreen = ActiveScreen();
	if (!targetScreen)
		return;
	const QRect monGeo = targetScreen->geometry();
	int x = monGeo.left() + (monGeo.width() - width) / 2;
	int y = monGeo.top() + (monGeo.height() - height) / 2;
	bool useCustomPos = false;

	if (draggable && hasSavedPos)
	{
		const QRect remembered(savedX, savedY, width, height);
		QScreen* savedScreen = nullptr;
		for (QScreen* s : QGuiApplication::screens())
		{
			if (s->geometry().intersects(remembered))
			{
				savedScreen = s;
				break;
			}
		}
		if (savedScreen)
		{
			targetScreen = savedScreen;
			const QRect sg = savedScreen->geometry();
			constexpr int kMinVisible = 160;
			x = std::clamp(savedX, sg.left() - (width - kMinVisible), sg.right() - kMinVisible);
			y = std::clamp(savedY, sg.top() - (height - kMinVisible), sg.bottom() - kMinVisible);
			useCustomPos = true;
		}
	}

	if (IsWaylandSession())
	{
		const QRect sg = targetScreen->geometry();
		g_overlayWidget->setLayerShellPosition(!useCustomPos, x - sg.left(), y - sg.top(),
			useCustomPos ? targetScreen : nullptr);
	}
	else
	{
		g_overlayWidget->move(x, y);
	}
}

void LinuxResizeMainWindow(int width, int height, int cornerRadius)
{
	if (!g_overlayWidget)
		return;
	g_overlayWidget->setCornerRadius(cornerRadius);
	g_overlayWidget->setFixedSize(width, height);
	g_overlayWidget->resize(width, height);
}

void LinuxShowMainWindow(int width, int height, bool draggable, bool hasSavedPos, int savedX, int savedY, int cornerRadius)
{
	if (!g_overlayWidget)
		return;
#ifdef HAVE_X11
	if (IsX11Session())
		SaveX11ActiveWindow(g_overlayWidget->winId());
#endif
	LinuxPositionMainWindow(width, height, draggable, hasSavedPos, savedX, savedY, cornerRadius);
	g_overlayWidget->renderNow();
	g_overlayWidget->show();
	g_overlayWidget->raise();
	g_overlayWidget->activateWindow();
	g_overlayWidget->setFocus(Qt::ActiveWindowFocusReason);
	UpdateTrayMenuLabels();
}

void LinuxHideMainWindow(bool returnFocus)
{
	if (!g_overlayWidget)
		return;
	g_overlayWidget->hide();
#ifdef HAVE_X11
	if (returnFocus && IsX11Session())
		RestoreX11ActiveWindow();
#else
	(void)returnFocus;
#endif
	UpdateTrayMenuLabels();
}

bool LinuxIsMainWindowFocused()
{
	return g_overlayWidget && g_overlayWidget->isVisible() && g_overlayWidget->isActiveWindow();
}

void LinuxFocusMainWindow()
{
	if (!g_overlayWidget || !g_overlayWidget->isVisible())
		return;
	g_overlayWidget->raise();
	g_overlayWidget->activateWindow();
	g_overlayWidget->setFocus(Qt::ActiveWindowFocusReason);
}

void LinuxShowPeekWindow(int& outWidth, int& outHeight)
{
	outWidth = 0;
	outHeight = 0;
	if (!g_peekWidget)
		return;
	QScreen* scr = ActiveScreen();
	if (!scr)
		return;
	g_peekWidget->configureOverlayForScreen(scr);
	outWidth = g_peekWidget->width();
	outHeight = g_peekWidget->height();
	g_peekWidget->renderNow();
	g_peekWidget->show();
}

void LinuxHidePeekWindow()
{
	if (g_peekWidget)
		g_peekWidget->hide();
}

void LinuxRepaintPeekWindowNow()
{
	if (g_peekWidget)
		g_peekWidget->renderNow();
}

bool LinuxPostTick()
{
	if (!g_qtApp)
		return false;
	return QMetaObject::invokeMethod(g_qtApp.get(), []() {
		if (g_cb.onTick)
			g_cb.onTick();
	}, Qt::QueuedConnection);
}

bool LinuxPostWebJob(void* jobPtr)
{
	if (!g_qtApp)
		return false;
	return QMetaObject::invokeMethod(g_qtApp.get(), [jobPtr]() {
		if (g_cb.onWebJob)
			g_cb.onWebJob(jobPtr);
	}, Qt::QueuedConnection);
}

bool LinuxPostLedFrame(void* framePtr)
{
	if (!g_qtApp)
		return false;
	return QMetaObject::invokeMethod(g_qtApp.get(), [framePtr]() {
		if (g_cb.onLedFrame)
			g_cb.onLedFrame(framePtr);
	}, Qt::QueuedConnection);
}

bool LinuxPostSyncSnapshot()
{
	if (!g_qtApp)
		return false;
	return QMetaObject::invokeMethod(g_qtApp.get(), []() {
		if (g_cb.onSyncSnapshot)
			g_cb.onSyncSnapshot();
	}, Qt::QueuedConnection);
}

void LinuxSetInputOwnership(bool ownsInput)
{
	if (ownsInput == g_lastInputOwnership)
		return;
	g_lastInputOwnership = ownsInput;
	if (ownsInput)
	{
		std::ofstream out(kInputActiveFlagPath, std::ios::binary | std::ios::trunc);
		if (out)
			out << ::getpid() << '\n';
	}
	else
	{
		::unlink(kInputActiveFlagPath);
	}
}

bool LinuxIsParentProcessAlive(int parentPid)
{
	if (parentPid <= 1)
		return true;
	return ::kill(static_cast<pid_t>(parentPid), 0) == 0 || errno == EPERM;
}

void LinuxAddTrayIcon(const uint8_t* pngData, size_t pngSize)
{
	if (!QSystemTrayIcon::isSystemTrayAvailable())
		return;
	QPixmap pix;
	if (pngData && pngSize > 0)
		pix.loadFromData(pngData, static_cast<uint>(pngSize));
	QIcon icon(pix);
	if (g_qtApp && !icon.isNull())
		g_qtApp->setWindowIcon(icon);

	g_trayIcon = std::make_unique<QSystemTrayIcon>(icon);
	g_trayIcon->setToolTip(QStringLiteral("LEGO Dimensions Toypad Picker"));

	g_trayMenu = std::make_unique<QMenu>();
	g_trayToggleAction = g_trayMenu->addAction(QStringLiteral("Show overlay"));
	QObject::connect(g_trayToggleAction, &QAction::triggered, []() {
		if (g_cb.onGlobalToggle)
			g_cb.onGlobalToggle();
	});
	QAction* settingsAct = g_trayMenu->addAction(QStringLiteral("Shortcut settings"));
	QObject::connect(settingsAct, &QAction::triggered, []() {
		if (g_cb.onTraySettings)
			g_cb.onTraySettings();
	});
	g_trayMenu->addSeparator();
	g_trayWebAction = g_trayMenu->addAction(QStringLiteral("Copy web remote address"));
	QObject::connect(g_trayWebAction, &QAction::triggered, []() {
		if (g_cb.onTrayCopyWebAddress)
			g_cb.onTrayCopyWebAddress();
	});
	g_trayMenu->addSeparator();
	QAction* exitAct = g_trayMenu->addAction(QStringLiteral("Exit"));
	QObject::connect(exitAct, &QAction::triggered, []() {
		if (g_cb.onTrayExit)
			g_cb.onTrayExit();
	});
	QObject::connect(g_trayMenu.get(), &QMenu::aboutToShow, []() {
		UpdateTrayMenuLabels();
	});

	g_trayIcon->setContextMenu(g_trayMenu.get());
	QObject::connect(g_trayIcon.get(), &QSystemTrayIcon::activated, [](QSystemTrayIcon::ActivationReason reason) {
		if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
		{
			if (g_cb.onGlobalToggle)
				g_cb.onGlobalToggle();
		}
	});
	g_trayIcon->show();
	g_trayIcon->showMessage(
		QStringLiteral("LEGO Dimensions Toypad Picker"),
		QStringLiteral("LegoToypad is running in the background. Use the toggle shortcut to show the picker."),
		QSystemTrayIcon::Information, 4000);
}

void LinuxRemoveTrayIcon()
{
	if (g_trayIcon)
	{
		g_trayIcon->hide();
		g_trayIcon.reset();
	}
	g_trayMenu.reset();
	g_trayToggleAction = nullptr;
	g_trayWebAction = nullptr;
}

void LinuxCopyTextToClipboard(const std::wstring& text)
{
	if (QClipboard* cb = QGuiApplication::clipboard())
		cb->setText(QString::fromStdWString(text));
}

bool LinuxRegisterGlobalHotkey(UINT modifiers, UINT vk)
{
	LinuxUnregisterGlobalHotkey();
	if (vk == 0 || modifiers == 0)
		return false;

#ifdef HAVE_X11
	if (IsX11Session() && g_qtApp)
	{
		if (!g_x11HotkeyFilter)
		{
			g_x11HotkeyFilter = std::make_unique<X11HotkeyFilter>();
			g_qtApp->installNativeEventFilter(g_x11HotkeyFilter.get());
		}
		return g_x11HotkeyFilter->registerKey(modifiers, vk);
	}
#endif

	if (IsWaylandSession())
	{
		if (!g_portalShortcuts)
		{
			g_portalShortcuts = std::make_unique<PortalGlobalShortcuts>([]() {
				if (g_cb.onGlobalToggle)
					g_cb.onGlobalToggle();
			});
		}
		if (g_portalShortcuts->isAvailable())
		{
			g_portalShortcuts->registerShortcut(modifiers, vk);
			return true;
		}
	}
	return false;
}

void LinuxUnregisterGlobalHotkey()
{
#ifdef HAVE_X11
	if (g_x11HotkeyFilter)
		g_x11HotkeyFilter->unregisterKey();
#endif
}

bool LinuxIsKeyHeldGlobally(UINT vk)
{
	if (vk == 0)
		return false;

#ifdef HAVE_X11
	if (IsX11Session())
	{
		Display* dpy = EnsureX11Display();
		if (!dpy)
			return false;
		const KeySym sym = KeySymFromVk(vk);
		if (sym == NoSymbol)
			return false;
		const KeyCode kc = XKeysymToKeycode(dpy, sym);
		if (kc == 0)
			return false;
		char keymap[32]{};
		XQueryKeymap(dpy, keymap);
		return (keymap[kc / 8] & (1 << (kc % 8))) != 0;
	}
#endif

	// On Wayland: if the user has read permission on /dev/input/event* (e.g. member of
	// the `input` group), query current key state via EVIOCGKEY without grabbing anything.
	// If unreadable, degrade silently to false (controller Sneak Peek still works via SDL2).
	const int evKey = EvdevKeyFromVk(vk);
	if (evKey < 0 || evKey >= KEY_MAX)
		return false;

	static bool s_scanned = false;
	static std::vector<int> s_kbdFds;
	if (!s_scanned)
	{
		s_scanned = true;
		std::error_code ec;
		for (const auto& entry : std::filesystem::directory_iterator("/dev/input", ec))
		{
			const std::string name = entry.path().filename().string();
			if (name.rfind("event", 0) != 0)
				continue;
			const int fd = ::open(entry.path().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
			if (fd < 0)
				continue;
			uint8_t evBits[(EV_MAX + 7) / 8]{};
			uint8_t keyBits[(KEY_MAX + 7) / 8]{};
			if (::ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) >= 0 &&
				(evBits[EV_KEY / 8] & (1u << (EV_KEY % 8))) &&
				::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) >= 0 &&
				(keyBits[KEY_SPACE / 8] & (1u << (KEY_SPACE % 8))))
			{
				s_kbdFds.push_back(fd);
			}
			else
			{
				::close(fd);
			}
		}
	}

	for (int fd : s_kbdFds)
	{
		uint8_t state[(KEY_MAX + 7) / 8]{};
		if (::ioctl(fd, EVIOCGKEY(sizeof(state)), state) >= 0)
		{
			if (state[evKey / 8] & (1u << (evKey % 8)))
				return true;
		}
	}
	return false;
}

void LinuxPlayWavBytes(const uint8_t* wavData, size_t wavSize)
{
	if (!wavData || wavSize < 44)
		return;
	std::lock_guard lock(g_audioMutex);

	SDL_RWops* rw = SDL_RWFromConstMem(wavData, static_cast<int>(wavSize));
	if (!rw)
		return;

	SDL_AudioSpec wavSpec{};
	Uint8* wavBuf = nullptr;
	Uint32 wavLen = 0;
	if (!SDL_LoadWAV_RW(rw, 1, &wavSpec, &wavBuf, &wavLen))
		return;

	if (!EnsureAudioDevice(wavSpec))
	{
		SDL_FreeWAV(wavBuf);
		return;
	}

	// Cut off any currently playing UI blip, matching Windows PlaySound(SND_ASYNC).
	SDL_ClearQueuedAudio(g_audioDevice);

	if (wavSpec.freq == g_audioSpec.freq &&
		wavSpec.format == g_audioSpec.format &&
		wavSpec.channels == g_audioSpec.channels)
	{
		SDL_QueueAudio(g_audioDevice, wavBuf, wavLen);
	}
	else
	{
		SDL_AudioCVT cvt{};
		if (SDL_BuildAudioCVT(&cvt, wavSpec.format, wavSpec.channels, wavSpec.freq,
				g_audioSpec.format, g_audioSpec.channels, g_audioSpec.freq) >= 0)
		{
			std::vector<Uint8> converted(static_cast<size_t>(wavLen) * static_cast<size_t>(std::max(1, cvt.len_mult)));
			std::memcpy(converted.data(), wavBuf, wavLen);
			cvt.buf = converted.data();
			cvt.len = static_cast<int>(wavLen);
			if (SDL_ConvertAudio(&cvt) == 0 && cvt.len_cvt > 0)
				SDL_QueueAudio(g_audioDevice, cvt.buf, static_cast<Uint32>(cvt.len_cvt));
		}
	}

	SDL_FreeWAV(wavBuf);
}

void LinuxStopAudio()
{
	std::lock_guard lock(g_audioMutex);
	if (g_audioDevice != 0)
		SDL_ClearQueuedAudio(g_audioDevice);
}

std::filesystem::path LinuxGetExecutablePath()
{
	std::vector<char> buf(4096);
	const ssize_t len = ::readlink("/proc/self/exe", buf.data(), buf.size() - 1);
	if (len > 0)
	{
		buf[static_cast<size_t>(len)] = '\0';
		return std::filesystem::path(buf.data());
	}
	return std::filesystem::current_path() / "LegoToypad";
}

std::filesystem::path LinuxGetDataDirectory()
{
	static std::filesystem::path cached;
	if (!cached.empty())
		return cached;

	const std::filesystem::path exeDir = LinuxGetExecutablePath().parent_path();
	const std::string dirStr = exeDir.string();
	const bool isSystemBinDir =
		dirStr == "/usr/bin" || dirStr == "/usr/local/bin" ||
		dirStr == "/bin" || dirStr == "/usr/sbin" || dirStr == "/sbin";

	std::error_code ec;
	// Portable mode when running from a writable non-system directory (matches Windows)
	// or when LegoToypad.ini already lives alongside the executable.
	if (!isSystemBinDir &&
		(std::filesystem::exists(exeDir / "LegoToypad.ini", ec) || ::access(dirStr.c_str(), W_OK) == 0))
	{
		cached = exeDir;
		return cached;
	}

	// Installed system-wide fallback: $XDG_CONFIG_HOME/LegoToypad (~/.config/LegoToypad)
	std::filesystem::path base;
	if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
		base = std::filesystem::path(xdg) / "LegoToypad";
	else if (const char* home = std::getenv("HOME"); home && *home)
		base = std::filesystem::path(home) / ".config" / "LegoToypad";
	else
		base = exeDir;

	std::filesystem::create_directories(base, ec);
	cached = base;
	return cached;
}

std::wstring LinuxGetLanAddress(uint16_t webPort)
{
	ifaddrs* ifList = nullptr;
	if (::getifaddrs(&ifList) != 0 || !ifList)
		return {};

	const std::vector<std::string> defaultIfaces = DefaultRouteInterfaces();
	std::wstring best;
	int bestScore = -1000000;

	for (ifaddrs* ifa = ifList; ifa != nullptr; ifa = ifa->ifa_next)
	{
		if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
			continue;
		if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0)
			continue;

		const auto* sin = reinterpret_cast<const sockaddr_in*>(ifa->ifa_addr);
		const uint32_t addr = ntohl(sin->sin_addr.s_addr);
		if ((addr >> 24) == 127) continue;
		if ((addr >> 16) == 0xA9FE) continue;
		if (addr == 0 || addr == 0xFFFFFFFFu) continue;

		const std::string name = ifa->ifa_name ? std::string(ifa->ifa_name) : std::string();
		int score = 0;
		if (IsWirelessInterface(name))
			score += 90;
		else if (name.rfind("en", 0) == 0 || name.rfind("eth", 0) == 0)
			score += 100;
		else
			score += 10;

		if (std::find(defaultIfaces.begin(), defaultIfaces.end(), name) != defaultIfaces.end())
			score += 20;
		if (HasVirtualIfaceMarker(name))
			score -= 60;

		const uint8_t b1 = static_cast<uint8_t>((addr >> 24) & 0xFF);
		const uint8_t b2 = static_cast<uint8_t>((addr >> 16) & 0xFF);
		const bool rfc1918 = (b1 == 10) || (b1 == 192 && b2 == 168) ||
			(b1 == 172 && b2 >= 16 && b2 <= 31);
		if (rfc1918)
			score += 15;

		char text[INET_ADDRSTRLEN]{};
		if (!::inet_ntop(AF_INET, &sin->sin_addr, text, sizeof(text)))
			continue;
		if (score > bestScore)
		{
			bestScore = score;
			best = L"http://" + LinuxWideFromUtf8(text) + L":" + std::to_wstring(webPort) + L"/";
		}
	}

	::freeifaddrs(ifList);
	return best;
}

bool LinuxIsPcPortRunning()
{
	static DWORD s_checkedAt = 0;
	static bool s_running = false;
	const DWORD now = GetTickCount();
	if (s_checkedAt != 0 && now - s_checkedAt <= 1000)
		return s_running;
	s_checkedAt = now == 0 ? 1 : now;

	s_running = false;
	std::error_code ec;
	for (const auto& entry : std::filesystem::directory_iterator("/proc", ec))
	{
		if (!entry.is_directory(ec))
			continue;
		const std::string pidStr = entry.path().filename().string();
		if (pidStr.empty() || !std::all_of(pidStr.begin(), pidStr.end(), [](unsigned char c) { return std::isdigit(c); }))
			continue;

		std::ifstream commFile(entry.path() / "comm");
		std::string comm;
		if (std::getline(commFile, comm))
		{
			std::string lower;
			for (unsigned char c : comm) lower.push_back(static_cast<char>(std::tolower(c)));
			if (lower == "lego_dimensions" || lower.find("lego_dimensions") != std::string::npos)
			{
				s_running = true;
				break;
			}
		}

		std::ifstream cmdFile(entry.path() / "cmdline", std::ios::binary);
		if (cmdFile)
		{
			std::string cmd((std::istreambuf_iterator<char>(cmdFile)), std::istreambuf_iterator<char>());
			std::string lower;
			lower.reserve(cmd.size());
			for (unsigned char c : cmd) lower.push_back(static_cast<char>(std::tolower(c)));
			if (lower.find("lego_dimensions") != std::string::npos)
			{
				s_running = true;
				break;
			}
		}
	}
	return s_running;
}

bool LinuxIsPcPortForeground()
{
#ifdef HAVE_X11
	if (IsX11Session())
	{
		Display* dpy = EnsureX11Display();
		if (!dpy)
			return false;
		Atom activeAtom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
		Atom pidAtom = XInternAtom(dpy, "_NET_WM_PID", True);
		if (!activeAtom || !pidAtom)
			return false;
		Atom actualType = 0;
		int actualFormat = 0;
		unsigned long nItems = 0, bytesAfter = 0;
		unsigned char* prop = nullptr;
		::Window active = 0;
		if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), activeAtom, 0, 1, False,
				XA_WINDOW, &actualType, &actualFormat, &nItems, &bytesAfter, &prop) == Success && prop)
		{
			if (nItems >= 1)
				active = *reinterpret_cast<::Window*>(prop);
			XFree(prop);
		}
		if (!active)
			return false;
		prop = nullptr;
		if (XGetWindowProperty(dpy, active, pidAtom, 0, 1, False,
				XA_CARDINAL, &actualType, &actualFormat, &nItems, &bytesAfter, &prop) == Success && prop)
		{
			bool match = false;
			if (nItems >= 1)
			{
				const unsigned long pid = *reinterpret_cast<unsigned long*>(prop);
				std::ifstream cmdFile("/proc/" + std::to_string(pid) + "/cmdline", std::ios::binary);
				if (cmdFile)
				{
					std::string cmd((std::istreambuf_iterator<char>(cmdFile)), std::istreambuf_iterator<char>());
					std::string lower;
					for (unsigned char c : cmd) lower.push_back(static_cast<char>(std::tolower(c)));
					match = lower.find("lego_dimensions") != std::string::npos;
				}
			}
			XFree(prop);
			return match;
		}
	}
#endif
	return LinuxIsPcPortRunning();
}

bool LinuxIsRecompiledRunning()
{
	if (LinuxIsPcPortRunning())
		return true;
	static DWORD s_checkedAt = 0;
	static bool s_running = false;
	const DWORD now = GetTickCount();
	if (s_checkedAt != 0 && now - s_checkedAt <= 1000)
		return s_running;
	s_checkedAt = now == 0 ? 1 : now;

	s_running = false;
	std::error_code ec;
	for (const auto& entry : std::filesystem::directory_iterator("/proc", ec))
	{
		if (!entry.is_directory(ec))
			continue;
		const std::string pidStr = entry.path().filename().string();
		if (pidStr.empty() || !std::all_of(pidStr.begin(), pidStr.end(), [](unsigned char c) { return std::isdigit(c); }))
			continue;

		std::ifstream commFile(entry.path() / "comm");
		std::string comm;
		if (std::getline(commFile, comm))
		{
			std::string lower;
			for (unsigned char c : comm) lower.push_back(static_cast<char>(std::tolower(c)));
			if (lower.find("legodimensions") != std::string::npos)
			{
				s_running = true;
				break;
			}
		}

		// Also inspect cmdline for Wine/Proton launching legodimensions.exe
		std::ifstream cmdFile(entry.path() / "cmdline", std::ios::binary);
		if (cmdFile)
		{
			std::string cmd((std::istreambuf_iterator<char>(cmdFile)), std::istreambuf_iterator<char>());
			std::string lower;
			lower.reserve(cmd.size());
			for (unsigned char c : cmd) lower.push_back(static_cast<char>(std::tolower(c)));
			if (lower.find("legodimensions.exe") != std::string::npos)
			{
				s_running = true;
				break;
			}
		}
	}
	return s_running;
}

bool LinuxIsRecompiledForeground()
{
#ifdef HAVE_X11
	if (IsX11Session())
	{
		Display* dpy = EnsureX11Display();
		if (!dpy)
			return false;
		Atom activeAtom = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
		Atom pidAtom = XInternAtom(dpy, "_NET_WM_PID", True);
		if (!activeAtom || !pidAtom)
			return false;
		Atom actualType = 0;
		int actualFormat = 0;
		unsigned long nItems = 0, bytesAfter = 0;
		unsigned char* prop = nullptr;
		::Window active = 0;
		if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), activeAtom, 0, 1, False,
				XA_WINDOW, &actualType, &actualFormat, &nItems, &bytesAfter, &prop) == Success && prop)
		{
			if (nItems >= 1)
				active = *reinterpret_cast<::Window*>(prop);
			XFree(prop);
		}
		if (!active)
			return false;
		prop = nullptr;
		if (XGetWindowProperty(dpy, active, pidAtom, 0, 1, False,
				XA_CARDINAL, &actualType, &actualFormat, &nItems, &bytesAfter, &prop) == Success && prop)
		{
			bool match = false;
			if (nItems >= 1)
			{
				const unsigned long pid = *reinterpret_cast<unsigned long*>(prop);
				std::ifstream cmdFile("/proc/" + std::to_string(pid) + "/cmdline", std::ios::binary);
				if (cmdFile)
				{
					std::string cmd((std::istreambuf_iterator<char>(cmdFile)), std::istreambuf_iterator<char>());
					std::string lower;
					for (unsigned char c : cmd) lower.push_back(static_cast<char>(std::tolower(c)));
					match = lower.find("legodimensions") != std::string::npos;
				}
			}
			XFree(prop);
			return match;
		}
	}
#endif
	// On Wayland, apps cannot inspect foreign focused windows; if the game is running, allow sneak peek.
	return LinuxIsRecompiledRunning();
}

void LinuxSetSocketRecvTimeoutMs(SOCKET sock, int timeoutMs)
{
	timeval tv{};
	tv.tv_sec = timeoutMs / 1000;
	tv.tv_usec = (timeoutMs % 1000) * 1000;
	::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

void LinuxSetSocketNonBlocking(SOCKET sock, bool nonBlocking)
{
	const int flags = ::fcntl(sock, F_GETFL, 0);
	if (flags < 0)
		return;
	::fcntl(sock, F_SETFL, nonBlocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
}

int LinuxSelectSocketWrite(SOCKET sock, int timeoutMs)
{
	fd_set writeSet;
	FD_ZERO(&writeSet);
	FD_SET(sock, &writeSet);
	fd_set errorSet = writeSet;
	timeval timeout{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
	const int ready = ::select(sock + 1, nullptr, &writeSet, &errorSet, &timeout);
	if (ready > 0 && FD_ISSET(sock, &writeSet))
		return 1;
	return 0;
}

int LinuxSelectSocketRead(SOCKET sock, int timeoutMs)
{
	fd_set readSet;
	FD_ZERO(&readSet);
	FD_SET(sock, &readSet);
	timeval timeout{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
	return ::select(sock + 1, &readSet, nullptr, nullptr, &timeout);
}

#endif  // !_WIN32
