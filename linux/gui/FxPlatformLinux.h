/*
 * FxSound Linux port: platform services used by the GUI where the Windows
 * build calls Win32 directly (registry, Run key, CreateProcess, ...).
 */
#pragma once

#include <JuceHeader.h>

namespace FxPlatform
{
	// Equivalent of RegDeleteTree(HKEY_CURRENT_USER, L"Software\\DFX"): clears
	// the DSP's saved state, which on Linux lives in ~/.config/fxsound/registry.conf.
	void deleteDspSettings();

	// Start `executable` (with no arguments) after `delay_seconds`, fully
	// detached from this process, so it survives this process exiting.
	bool launchDetached(const juce::File& executable, int delay_seconds);

	// "Launch on startup": an XDG autostart entry, ~/.config/autostart/fxsound.desktop.
	bool isLaunchOnStartup();
	void setLaunchOnStartup(bool launch_on_startup);

	// The status logo the Windows build loads from .ico resources (red or blue
	// when processing, white when on, gray when off), rendered from BinaryData SVGs.
	juce::Image renderLogo(bool power, bool processing, bool dark_theme, int size);

	// True when a freedesktop system tray (XEmbed, _NET_SYSTEM_TRAY_Sn) is
	// running. Without one JUCE's tray icon would show up as an empty window.
	bool hasSystemTray();

	// Quit cleanly on SIGTERM/SIGINT/SIGHUP (logout, kill, Ctrl+C), so the
	// passthru hands the default sink back to the real device. `on_quit` runs
	// on the message thread.
	void installQuitSignalHandlers(std::function<void()> on_quit);

	// Single instance (JUCE's MessageManager::broadcastMessage is a no-op on
	// Linux, so a second FxSound could never reach the first). Binding a per-user
	// abstract Unix socket is the instance lock. Returns true when another
	// instance owns it: `commandline` was delivered to it and `reply` holds its
	// answer; this process should then exit.
	bool forwardToRunningInstance(const juce::String& commandline, juce::String& reply);

	// In the primary instance: serve command lines from later launches. The
	// handler runs on the message thread; what it returns is sent back.
	void startInstanceServer(std::function<juce::String(const juce::String&)> handler);
}
