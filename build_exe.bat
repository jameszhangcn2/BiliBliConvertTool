@echo off
pyinstaller -w -F -n "Bilibili_M4SmergeTools" bilibili_m4s_merge.py
echo =================================
echo 打包完成！exe 在 dist 文件夹
pause
