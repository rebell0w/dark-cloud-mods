@echo off
rem Drop a character model (.fbx .glb .gltf .vrm .blend, rigged) on this file to make Toan look like it.
if "%~1"=="" (
  echo Drag a character model file onto this .bat ^(FBX, GLB, glTF, VRM or .blend, with a skeleton^).
  pause
  exit /b 1
)
py "%~dp0tools\toan_swap.py" "%~1"
pause
