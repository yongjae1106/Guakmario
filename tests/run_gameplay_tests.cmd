@echo off
setlocal
where cl >nul 2>nul
if errorlevel 1 (
  echo Run from a Visual Studio x64 Native Tools Command Prompt.
  exit /b 1
)
set "src=%~dp0..\guakmario"
set "out=%~dp0x64\gameplay"
if not exist "%out%" mkdir "%out%" || exit /b 1
pushd "%out%" || exit /b 1
cl /nologo /MP4 /EHsc /utf-8 /UNDEBUG /MD /I "%src%" /c ^
  "%src%\collision.cpp" "%src%\data.cpp" "%src%\game.cpp" "%src%\input.cpp" ^
  "%src%\item.cpp" "%src%\item_pickup.cpp" "%src%\map.cpp" "%src%\monster.cpp" ^
  "%src%\network.cpp" "%src%\player.cpp" "%src%\shot.cpp" "%src%\sound.cpp" "%src%\transform.cpp"
if errorlevel 1 goto failed
set "objects=collision.obj data.obj game.obj input.obj item.obj item_pickup.obj map.obj monster.obj network.obj player.obj shot.obj sound.obj transform.obj"
for %%T in (bowser_combat_test player_actions_test monster_behavior_test) do (
  cl /nologo /EHsc /utf-8 /UNDEBUG /MD /I "%src%" "%~dp0%%T.cpp" %objects% user32.lib gdi32.lib /Fe:%%T.exe
  if errorlevel 1 goto failed
  %%T.exe
  if errorlevel 1 goto failed
)
popd
exit /b 0
:failed
popd
exit /b 1
