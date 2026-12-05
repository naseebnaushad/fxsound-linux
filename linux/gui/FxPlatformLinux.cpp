/*
 * FxSound Linux port: platform services for the GUI (see FxPlatformLinux.h).
 */
#include "FxPlatformLinux.h"

#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <thread>
#include <sys/socket.h>
#include <sys/un.h>

bool fxHasXEmbedTray(); // X11Tray.cpp

// Defined in linux/compat/ptutil_linux.cpp (part of libdfxdsp.a). The
// signature contains no `long`, so it links the same from LP64 GUI code.
int regRemoveKey_Wide(int i_key_class, wchar_t *wcp_keyname);

namespace
{
	constexpr int kRegCurrentUser = 4; // REG_CURRENT_USER in dsp/ptutil/include/reg.h

	juce::File autostartFile()
	{
		auto config = juce::SystemStats::getEnvironmentVariable("XDG_CONFIG_HOME", {});
		juce::File base = config.isNotEmpty() ? juce::File(config)
		                                      : juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(".config");
		return base.getChildFile("autostart").getChildFile("fxsound.desktop");
	}

	// Desktop entry Exec= quoting (freedesktop spec: quote with "", escape " ` $ \).
	juce::String quoteExec(const juce::String& path)
	{
		juce::String escaped;
		for (auto c : path)
		{
			if (c == '"' || c == '`' || c == '$' || c == '\\')
				escaped << '\\';
			escaped << c;
		}
		return "\"" + escaped + "\"";
	}

	int instance_fd = -1; // listening socket of the primary instance

	// Abstract socket (no file to go stale after a crash), one per user.
	socklen_t instanceAddress(sockaddr_un& addr)
	{
		addr = {};
		addr.sun_family = AF_UNIX;
		auto name = "fxsound-instance-" + std::to_string(getuid());
		std::memcpy(addr.sun_path + 1, name.data(), name.size()); // sun_path[0] = 0: abstract
		return (socklen_t)(offsetof(sockaddr_un, sun_path) + 1 + name.size());
	}

	bool writeAll(int fd, const std::string& data)
	{
		size_t done = 0;
		while (done < data.size())
		{
			auto n = send(fd, data.data() + done, data.size() - done, MSG_NOSIGNAL);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				return false;
			done += (size_t)n;
		}
		return true;
	}

	std::string readAll(int fd, size_t limit)
	{
		std::string data;
		char buf[4096];
		while (data.size() < limit)
		{
			auto n = recv(fd, buf, sizeof(buf), 0);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0)
				break;
			data.append(buf, (size_t)n);
		}
		return data;
	}

	int quit_pipe[2] = { -1, -1 };

	void onQuitSignal(int sig)
	{
		// Async-signal-safe: just wake the watcher thread.
		unsigned char b = (unsigned char)sig;
		[[maybe_unused]] auto r = write(quit_pipe[1], &b, 1);
	}
}

namespace FxPlatform
{
	void deleteDspSettings()
	{
		wchar_t key[] = L"Software\\DFX";
		regRemoveKey_Wide(kRegCurrentUser, key);
	}

	bool launchDetached(const juce::File& executable, int delay_seconds)
	{
		const auto path = executable.getFullPathName().toStdString();
		const auto delay = std::to_string(juce::jmax(0, delay_seconds));

		pid_t pid = fork();
		if (pid < 0)
			return false;
		if (pid == 0)
		{
			// Double fork so the relaunched app is reparented to init and never
			// becomes a zombie of (or gets killed with) this process.
			setsid();
			pid_t grandchild = fork();
			if (grandchild != 0)
				_exit(grandchild < 0 ? 1 : 0);
			signal(SIGHUP, SIG_IGN);
			execl("/bin/sh", "sh", "-c", "sleep \"$1\"; exec \"$0\"", path.c_str(), delay.c_str(), (char*)nullptr);
			_exit(127);
		}
		int status = 0;
		waitpid(pid, &status, 0);
		return WIFEXITED(status) && WEXITSTATUS(status) == 0;
	}

	bool isLaunchOnStartup()
	{
		return autostartFile().existsAsFile();
	}

	void setLaunchOnStartup(bool launch_on_startup)
	{
		auto file = autostartFile();
		if (!launch_on_startup)
		{
			file.deleteFile();
			return;
		}

		auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
		juce::String entry;
		entry << "[Desktop Entry]\n"
		      << "Type=Application\n"
		      << "Name=FxSound\n"
		      << "Comment=Audio enhancer\n"
		      << "Exec=" << quoteExec(exe.getFullPathName()) << "\n"
		      << "Icon=fxsound\n"
		      << "Terminal=false\n"
		      << "X-GNOME-Autostart-enabled=true\n";
		file.getParentDirectory().createDirectory();
		file.replaceWithText(entry);
	}

	juce::Image renderLogo(bool power, bool processing, bool dark_theme, int size)
	{
		const char* svg = BinaryData::logowhite_svg;
		int svg_size = BinaryData::logowhite_svgSize;
		float opacity = power ? 1.0f : 0.45f; // dimmed white stands in for the gray logo
		if (power && processing)
		{
			svg = dark_theme ? BinaryData::logored_svg : BinaryData::logoblue_svg;
			svg_size = dark_theme ? BinaryData::logored_svgSize : BinaryData::logoblue_svgSize;
		}

		juce::Image image(juce::Image::ARGB, size, size, true);
		if (auto drawable = juce::Drawable::createFromImageData(svg, (size_t)svg_size))
		{
			juce::Graphics g(image);
			drawable->drawWithin(g, juce::Rectangle<float>(0, 0, (float)size, (float)size).reduced(size / 32.0f),
			                     juce::RectanglePlacement::centred, opacity);
		}
		return image;
	}

	bool hasSystemTray()
	{
		return fxHasXEmbedTray();
	}

	void installQuitSignalHandlers(std::function<void()> on_quit)
	{
		if (quit_pipe[0] >= 0 || pipe2(quit_pipe, O_CLOEXEC) != 0)
			return;

		std::thread([on_quit = std::move(on_quit)]()
		{
			unsigned char sig = 0;
			while (read(quit_pipe[0], &sig, 1) < 0 && errno == EINTR) {}
			juce::MessageManager::callAsync(on_quit);
		}).detach();

		struct sigaction sa = {};
		sa.sa_handler = onQuitSignal;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART;
		sigaction(SIGTERM, &sa, nullptr);
		sigaction(SIGINT, &sa, nullptr);
		sigaction(SIGHUP, &sa, nullptr);
	}

	bool forwardToRunningInstance(const juce::String& commandline, juce::String& reply)
	{
		sockaddr_un addr;
		auto len = instanceAddress(addr);

		instance_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (instance_fd < 0)
			return false;
		if (bind(instance_fd, (sockaddr*)&addr, len) == 0 && listen(instance_fd, 8) == 0)
			return false; // we are the primary instance
		close(instance_fd);
		instance_fd = -1;

		int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0)
			return false;
		timeval timeout = { 10, 0 };
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
		if (connect(fd, (sockaddr*)&addr, len) != 0)
		{
			close(fd);
			return false; // owner just exited: run as primary (without a server)
		}
		writeAll(fd, commandline.toStdString());
		shutdown(fd, SHUT_WR);
		reply = juce::String::fromUTF8(readAll(fd, 1 << 20).c_str());
		close(fd);
		return true;
	}

	void startInstanceServer(std::function<juce::String(const juce::String&)> handler)
	{
		if (instance_fd < 0)
			return;

		std::thread([handler = std::move(handler)]()
		{
			for (;;)
			{
				int fd = accept4(instance_fd, nullptr, nullptr, SOCK_CLOEXEC);
				if (fd < 0)
				{
					if (errno == EINTR || errno == ECONNABORTED)
						continue;
					return;
				}

				// Abstract sockets have no file permissions: only serve our own user.
				ucred cred = {};
				socklen_t cred_len = sizeof(cred);
				if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) != 0 || cred.uid != getuid())
				{
					close(fd);
					continue;
				}

				timeval timeout = { 5, 0 };
				setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
				auto commandline = juce::String::fromUTF8(readAll(fd, 64 * 1024).c_str());

				struct Call { juce::WaitableEvent done; juce::String reply; };
				auto call = std::make_shared<Call>();
				juce::MessageManager::callAsync([call, handler, commandline]
				{
					call->reply = handler(commandline);
					call->done.signal();
				});
				// On timeout `call` stays owned by the pending lambda; don't touch its reply.
				bool done = call->done.wait(10000);
				writeAll(fd, done ? call->reply.toStdString() : std::string());
				close(fd);
			}
		}).detach();
	}
}
