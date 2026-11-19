@echo off
set "WEBGLANCE_ZCAT=1"
cd /d "C:\Users\LyuRongjian\Projects\webglance"
start "" build\webglance.exe --html tests\zcat_island.html --width 900 --height 720
