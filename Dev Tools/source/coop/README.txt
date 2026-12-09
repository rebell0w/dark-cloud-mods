Dev Tools console for Dark Cloud Co-op (D:\Games\PCSX2\CoopBuild\Chronicle\mods\Dark Cloud Co-op).
devtools.patch is applied by that tree's build\build.ps1 after build\graphics\graphics.patch (a copy lives in build\devtools\).
It adds port/src/devtools/dev_console_coop.cpp (outside the lockstep snapshot), hooks in app/gameloop.cpp, coop/netplay.cpp
(OwnInput: neutral pad while typing) and game/gamepad.cpp, command kind kCmdDevTools = 60 in coop/netplay_cmd.hpp, and
CoopDevTeleport() at the end of coop/coop_town.cpp. Only tp/tpa change the world, through the lockstep; other world commands
say they are single-player only. To change it: edit the files in a staged tree, regenerate the patch (git diff), rebuild.
