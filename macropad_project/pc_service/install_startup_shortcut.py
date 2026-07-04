"""
install_startup_shortcut.py - run this ONCE, manually, after you've
confirmed `python macropad_service.py` works correctly from a terminal.

It drops a .lnk shortcut into your Windows Startup folder that launches
the service with pythonw.exe (the windowless variant of the Python
interpreter also installed alongside python.exe) so it runs silently in
the background every time you log in - no terminal window, no manual
step, matching the "just plug it in" goal for the finished project.

Re-run it any time to refresh the shortcut (e.g. if you move the project
folder) - it overwrites the previous one.
"""

import os
import sys

import winshell
from win32com.client import Dispatch


def main():
    project_dir = os.path.dirname(os.path.abspath(__file__))
    script_path = os.path.join(project_dir, "macropad_service.py")

    if not os.path.isfile(script_path):
        print(f"Could not find {script_path} - run this script from inside pc_service/")
        sys.exit(1)

    # pythonw.exe lives next to python.exe in the same install / venv.
    python_exe = sys.executable
    pythonw_exe = python_exe.replace("python.exe", "pythonw.exe")
    if not os.path.isfile(pythonw_exe):
        print("Could not locate pythonw.exe next to the current Python interpreter.")
        print(f"  python.exe was: {python_exe}")
        print("Falling back to python.exe - a console window will briefly flash at login.")
        pythonw_exe = python_exe

    startup_folder = winshell.startup()
    shortcut_path = os.path.join(startup_folder, "Macropad Service.lnk")

    shell = Dispatch("WScript.Shell")
    shortcut = shell.CreateShortCut(shortcut_path)
    shortcut.Targetpath = pythonw_exe
    shortcut.Arguments = f'"{script_path}"'
    shortcut.WorkingDirectory = project_dir
    shortcut.WindowStyle = 7  # minimized, belt-and-suspenders alongside pythonw
    shortcut.IconLocation = pythonw_exe
    shortcut.Description = "Smart Macropad PC service (stats + media + audio bridge)"
    shortcut.save()

    print(f"Startup shortcut created: {shortcut_path}")
    print("The service will now start automatically the next time you log in.")
    print("To test immediately without logging out, double-click that shortcut now.")


if __name__ == "__main__":
    main()
