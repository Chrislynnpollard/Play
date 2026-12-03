# Video Player Editor workspace

Open `Video Player Editor.code-workspace` in Visual Studio Code, or use the
`Video Player Editor Workspace` shortcut in `~/Desktop/projects`.

The source is in `~/video-player-qt`. To rebuild on this computer:

```sh
cmake -S ~/video-player-qt -B ~/video-player-qt/build
cmake --build ~/video-player-qt/build
```

The project requires a C++17 compiler, CMake, Qt 5 Widgets and Multimedia,
pkg-config, and FFmpeg development libraries. Run the application with
`~/video-player-qt/build/VideoPlayerEditor`.

The source is also available on GitHub. To recover it into a new directory:

```sh
git clone https://github.com/Chrislynnpollard/Play.git video-player-qt
```

Open the workspace in the cloned directory, then configure and build it.
GitHub contains committed changes only; commit and push new work to update it.

A dated recovery archive is stored in `~/Backups`. To restore it, extract the
archive into a location that does not already contain `video-player-qt`, then
open the workspace inside the extracted folder. Reconfigure and rebuild after
moving the project or restoring it on another computer. The desktop shortcut
uses the original `~/video-player-qt` path.

The archive is a snapshot, not an automatic backup. Copy it to another device
or cloud storage, and make a fresh backup after changes you want to preserve.