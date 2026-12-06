@echo off
"C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat" SpaceVoxelEditor Win64 Development -Project="%~dp0SpaceVoxel.uproject" -WaitMutex
pause