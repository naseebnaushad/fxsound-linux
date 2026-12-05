/*
 * FxSound Linux port: system tray detection. Kept apart from JUCE code
 * because Xlib's typedefs (Time, Font, Drawable) clash with `using namespace juce`.
 */
#include <X11/Xlib.h>
#include <string>

bool fxHasXEmbedTray()
{
	Display* display = XOpenDisplay(nullptr);
	if (display == nullptr)
		return false;
	auto name = "_NET_SYSTEM_TRAY_S" + std::to_string(DefaultScreen(display));
	Atom selection = XInternAtom(display, name.c_str(), True);
	bool found = selection != None && XGetSelectionOwner(display, selection) != None;
	XCloseDisplay(display);
	return found;
}
