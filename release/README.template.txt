TriuneFCT3D {{VERSION}} (preview) - 3D floating combat text for Project Triune
==============================================================================

Your damage, heals, crits, misses, loot and coin from sales float up from the
mob (or player) they belong to, in the 3D world, the way newer EverQuest
clients show them.

FOR PROJECT TRIUNE ONLY. TriuneFCT3D uses Triune's client add-on and was
tested against one exact Triune client build (listed at the bottom). When
Triune updates the client, TriuneFCT3D switches itself off and says so, until
a new TriuneFCT3D version supports the update. The game keeps working normally.

This is a fan-made add-on. Daybreak Game Company and the Project Triune staff
do not make or support it.


INSTALL
-------
1. Close EverQuest.
2. Extract this zip into your Project Triune folder (the folder that contains
   eqgame.exe and nmspatcher.exe). Afterwards you should have:
     <Triune folder>\Play_Triune_FCT.bat
     <Triune folder>\extra\TriuneFCT3D\TriuneFCT3DLoader.exe
     <Triune folder>\extra\TriuneFCT3D\TriuneFCT3D.dll
3. From now on, start the game with Play_Triune_FCT.bat instead of
   nmspatcher.exe. The .bat starts the TriuneFCT3D loader and then the normal
   Triune patcher. You can make a desktop shortcut to the .bat.
4. A few seconds after you enter the world, chat shows:
     [TriuneFCT3D] Version {{VERSION}} loaded - type /fct help for options.
   Type /fct test to see sample numbers over your target.

Nothing is installed outside the Triune folder, and the Triune patcher does
not touch these files. Settings are saved in the [FloatingCombat] section of
eqclient.ini.


COMMANDS
--------
  /fct status                    version, client check and current settings
  /fct test                      sample numbers over your target (or you)
  /fct on | off                  turn the text on or off
  /fct occlude on|off            hide text behind walls and terrain
  /fct you 0|1|2                 your hits and heals    (0 off, 1 all, 2 numbers only)
  /fct self 0|1|2                hits and heals on you  (0 off, 1 all, 2 numbers only)
  /fct other 0|1|2               other players' hits    (0 off, 1 all, 2 numbers only)
  /fct loot on|off               looted items and coin
  /fct sell on|off               coin from selling
  /fct gravity <n>               how fast text falls back
  /fct velocity <min> <max>      how fast text flies up
  /fct angle <min> <max>         spread of the fan, in degrees (90 = straight up)
  /fct scale you|self|other <n>  text size, e.g. 1.25
  /fct distance <n>              hide text further away than this
  /fct duration <seconds>        how long text stays up
  /fct reload                    re-read [FloatingCombat] from eqclient.ini
  /fct unload                    remove TriuneFCT3D from the running game


TROUBLESHOOTING
---------------
If something goes wrong, TriuneFCT3D shows a message box that says what to do:

  "not inside your Project Triune folder"
      Extract the zip into the folder that contains eqgame.exe.

  "the game is running as administrator and this launcher is not"
      Start the game and Play_Triune_FCT.bat the same way. Both normally is
      recommended; both as administrator also works.

  "Project Triune has updated ..."
      Triune changed the client. Wait for a new TriuneFCT3D version.

  "TriuneFCT3D.dll was not found" or "could not be loaded"
      Usually antivirus; see below.

No message and no text? Look in extra\TriuneFCT3D\:
  loader.log        should say "Injected TriuneFCT3D.dll"
  triune_fct3d.log  should say "Startup complete (hooks=OK)"
Then type /fct status and /fct test in game.

Antivirus / SmartScreen: the loader works by loading TriuneFCT3D.dll into
eqgame.exe. Many game add-ons work this way, and some antivirus programs flag
the technique. You can check that your copy is unmodified: compare the
SHA-256 values in SHA256SUMS.txt with the output of this PowerShell command
(upper or lower case does not matter):
    Get-FileHash extra\TriuneFCT3D\*.dll, extra\TriuneFCT3D\*.exe
{{SOURCE_LINE}}If you don't trust it, don't run it.

Tested on: the native DX9 renderer, 1920x1080, UI scale 100%.
Not tested yet: the nmsdx11 renderer, other UI scales and resolutions.

Reporting a bug: include loader.log and triune_fct3d.log. They contain your
Triune folder path, which may include your Windows user name; edit that out
if you like.


UNINSTALL
---------
1. Close EverQuest.
2. Delete the folder <Triune folder>\extra\TriuneFCT3D\ and the file
   <Triune folder>\Play_Triune_FCT.bat.
3. Optional: delete the [FloatingCombat] section from eqclient.ini.
Start the game with nmspatcher.exe again.


LICENSE
-------
TriuneFCT3D is free software under the MIT License; see LICENSE.txt.
EverQuest is a registered trademark of Daybreak Game Company LLC.


TESTED CLIENT BUILD
-------------------
{{TESTED_CLIENT}}
