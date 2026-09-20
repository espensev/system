@echo off
setlocal DisableDelayedExpansion
set "BATCH_CAPTURE_1=%~1"
set "BATCH_CAPTURE_2=%~2"
set "BATCH_CAPTURE_3=%~3"
"%BATCH_TEST_EXE%" --capture
exit /b %errorlevel%
