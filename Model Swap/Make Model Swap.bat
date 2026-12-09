@echo off
rem Drop a model file (.fbx .glb .gltf .vrm .obj .blend) on this file to put it in place of any model in the game.
rem Run it without a file to see the swaps you have and take them off.
if "%~1"=="" (
  py "%~dp0tools\model_swap.py" --swaps
  echo.
  echo To swap: drag a model file onto this .bat. To take a swap off: py "%~dp0tools\model_swap.py" --remove ^<id or name or all^>
  pause
  exit /b 0
)
py "%~dp0tools\model_swap.py" "%~1"
pause
