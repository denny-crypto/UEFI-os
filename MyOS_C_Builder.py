

import tkinter as tk

from tkinter import ttk, messagebox

from pathlib import Path

import subprocess

import re

import uuid

import shutil

import threading

import queue

import sys

from datetime import datetime



# ==========================================

# MYOS C APPLICATION BUILDER

# ==========================================



MYOS = Path(r"C:\MyOS")

EDK2 = MYOS / "edk2"



APP_PROJECTS = EDK2 / "MyOS" / "Applications"

APP_OUTPUT = MYOS / "DCFRoot" / "APPS"



DSC = EDK2 / "MyOS" / "Bootloader" / "Bootloader.dsc"



DCF_TOOL = Path(r"C:\local_shared\test zip\dcf5.py")

DCF_ROOT = MYOS / "DCFRoot"

DCF_ARCHIVE = MYOS / "MyOS_boot_test.dcf"



BOOT_ARCHIVE = MYOS / "BootImage" / "EFI" / "BOOT" / "MyOS.dcf"



ISO_BUILDER = MYOS / "make_iso.py"

LOG_FILE = MYOS / "MyOS_C_Builder.log"



BUILD_COMMAND = [

    "build",

    "-a", "X64",

    "-t", "VS2026",

    "-b", "DEBUG",

    "-p", "MyOS\\Bootloader\\Bootloader.dsc"

]



STARTER_CODE = r'''#include <Uefi.h>

#include <Library/UefiLib.h>

#include <Library/UefiBootServicesTableLib.h>



EFI_STATUS

EFIAPI

UefiMain(

    IN EFI_HANDLE ImageHandle,

    IN EFI_SYSTEM_TABLE *SystemTable

)

{

    EFI_INPUT_KEY Key;

    UINTN EventIndex;



    Print(L"**\n**");

    Print(L"====================================**\n**");

    Print(L"       MYOS CUSTOM APPLICATIO&#x4E;**\n**");

    Print(L"====================================**\n\n**");



    Print(L"Hello from your new MyOS application!**\n**");

    Print(L"This program was compiled from C.**\n\n**");



    Print(L"Press any key to return to MyOS...**\n**");



    gBS->WaitForEvent(

        1,

        &SystemTable->ConIn->WaitForKey,

        &EventIndex

    );



    SystemTable->ConIn->ReadKeyStroke(

        SystemTable->ConIn,

        &Key

    );



    return EFI_SUCCESS;

}

'''



messages = queue.Queue()

log_lock = threading.Lock()





def send_log(value):

    value = str(value)

    messages.put(("log", value))



    try:

        with log_lock:

            with LOG_FILE.open("a", encoding="utf-8") as file:

                file.write(value + "\n")

    except Exception:

        pass





def run_command(command, working_directory):

    send_log("")

    send_log("RUNNING COMMAND:")

    send_log(" ".join(str(x) for x in command))

    send_log("Working directory: " + str(working_directory))

    send_log("")



    try:

        process = subprocess.Popen(

            command,

            cwd=str(working_directory),

            stdout=subprocess.PIPE,

            stderr=subprocess.STDOUT,

            text=True,

            errors="replace",

            bufsize=1

        )



        if process.stdout is not None:

            for line in process.stdout:

                send_log(line.rstrip())



        return_code = process.wait()



        send_log("")

        send_log("Command exit code: " + str(return_code))



        return return_code



    except Exception as error:

        send_log("Could not start command:")

        send_log(str(error))

        raise





def check_required_paths():

    required = [

        EDK2,

        DSC,

        DCF_TOOL,

        DCF_ROOT,

        ISO_BUILDER

    ]



    for path in required:

        if not path.exists():

            raise RuntimeError(

                "Required path not found:\n" + str(path)

            )



    if shutil.which("build") is None:

        raise RuntimeError(

            "The EDK II build command was not found.\n\n"

            "Start this program from the VS2026 Developer "

            "Command Prompt after running edksetup.bat."

        )





def add_application_to_dsc(name):

    component = f"MyOS/Applications/{name}/{name}.inf"



    dsc_text = DSC.read_text(encoding="utf-8-sig")



    if component.lower() in dsc_text.lower():

        send_log("Application is already registered in Bootloader.dsc.")

        return



    with DSC.open("a", encoding="utf-8") as file:

        file.write("\n  " + component + "\n")



    send_log("Registered application in Bootloader.dsc:")

    send_log(component)





def build_worker(name, code, make_iso):

    try:

        with log_lock:

            LOG_FILE.write_text(

                "MYOS C APPLICATION BUILDER LOG\n"

                + datetime.now().strftime("%Y-%m-%d %H:%M:%S")

                + "\n\n",

                encoding="utf-8"

            )



        send_log("========================================")

        send_log("       MYOS C APPLICATION BUILDER")

        send_log("========================================")

        send_log("Application: " + name)



        # Check environment.



        send_log("")

        send_log("Checking required files...")

        check_required_paths()



        APP_PROJECTS.mkdir(parents=True, exist_ok=True)

        APP_OUTPUT.mkdir(parents=True, exist_ok=True)



        # Create application project.



        project = APP_PROJECTS / name

        project.mkdir(parents=True, exist_ok=True)



        c_file = project / (name + ".c")

        inf_file = project / (name + ".inf")



        send_log("Saving C source...")

        c_file.write_text(code, encoding="utf-8")



        guid = str(uuid.uuid4()).upper()



        inf_text = f"""[Defines]

  INF_VERSION                    = 0x0001001B

  BASE_NAME                      = {name}

  FILE_GUID                      = {guid}

  MODULE_TYPE                    = UEFI_APPLICATION

  VERSION_STRING                 = 1.0

  ENTRY_POINT                    = UefiMain



[Sources]

  {name}.c



[Packages]

  MdePkg/MdePkg.dec



[LibraryClasses]

  UefiApplicationEntryPoint

  UefiLib

  UefiBootServicesTableLib


[Guids]

  gEfiFileInfoGuid

"""



        inf_file.write_text(inf_text, encoding="utf-8")



        send_log("Created project: " + str(project))

        send_log("Created INF file: " + str(inf_file))



        # Register application.



        add_application_to_dsc(name)



        # Prepare expected EFI output.



        efi_file = (

            EDK2

            / "Build"

            / "MyOS"

            / "DEBUG_VS2026"

            / "X64"

            / (name + ".efi")

        )



        # Remove an old output so a failed build cannot

        # accidentally copy an older application.



        if efi_file.exists():

            efi_file.unlink()

            send_log("Removed previous EFI output.")



        # Compile.



        send_log("")

        send_log("========================================")

        send_log("COMPILING UEFI APPLICATION...")

        send_log("========================================")



        return_code = run_command(BUILD_COMMAND, EDK2)



        if return_code != 0:

            raise RuntimeError(

                "EDK II compilation failed.\n"

                "Check the build output and log file."

            )



        if not efi_file.exists():

            raise RuntimeError(

                "Build reported success, but the EFI file "

                "was not found:\n" + str(efi_file)

            )



        if efi_file.stat().st_size == 0:

            raise RuntimeError("The generated EFI file is empty.")



        send_log("")

        send_log("COMPILATION SUCCESSFUL!")

        send_log("EFI file: " + str(efi_file))

        send_log("EFI size: " + str(efi_file.stat().st_size) + " bytes")



        # Copy EFI into DCF source folder.



        destination = APP_OUTPUT / (name + ".efi")



        send_log("")

        send_log("Copying EFI application into DCFRoot...")



        shutil.copy2(efi_file, destination)



        if not destination.exists():

            raise RuntimeError("The EFI application copy failed.")



        send_log("Application copied successfully:")

        send_log(str(destination))



        # Rebuild DCF5.



        send_log("")

        send_log("========================================")

        send_log("REBUILDING DCF5 ARCHIVE...")

        send_log("========================================")



        return_code = run_command(

            [

                sys.executable,

                str(DCF_TOOL),

                "create",

                str(DCF_ROOT),

                str(DCF_ARCHIVE)

            ],

            MYOS

        )



        if return_code != 0:

            raise RuntimeError("DCF5 archive creation failed.")



        if not DCF_ARCHIVE.exists():

            raise RuntimeError("DCF5 archive was not created.")



        if DCF_ARCHIVE.stat().st_size == 0:

            raise RuntimeError("DCF5 archive is empty.")



        send_log("DCF5 archive created:")

        send_log(str(DCF_ARCHIVE))

        send_log("Archive size: " + str(DCF_ARCHIVE.stat().st_size) + " bytes")



        # Copy DCF5 into boot image.



        send_log("")

        send_log("Copying DCF5 archive into boot image...")



        BOOT_ARCHIVE.parent.mkdir(parents=True, exist_ok=True)

        shutil.copy2(DCF_ARCHIVE, BOOT_ARCHIVE)



        if not BOOT_ARCHIVE.exists():

            raise RuntimeError("Could not update the boot image archive.")



        send_log("Boot image archive updated:")

        send_log(str(BOOT_ARCHIVE))



        # Rebuild ISO if selected.



        if make_iso:

            send_log("")

            send_log("========================================")

            send_log("REBUILDING MYOS ISO...")

            send_log("========================================")



            return_code = run_command(

                [

                    sys.executable,

                    str(ISO_BUILDER)

                ],

                MYOS

            )



            if return_code != 0:

                raise RuntimeError("ISO creation failed.")



            iso_file = MYOS / "MyOS.iso"



            if not iso_file.exists():

                raise RuntimeError(

                    "ISO builder finished, but MyOS.iso was not found."

                )



            send_log("ISO rebuilt successfully:")

            send_log(str(iso_file))



        # Finished.



        send_log("")

        send_log("========================================")

        send_log("           BUILD COMPLETED!")

        send_log("========================================")

        send_log("Application: " + name + ".efi")

        send_log("DCF5 archive: MyOS.dcf")



        if make_iso:

            send_log("ISO: MyOS.iso")



        send_log("")

        send_log("Your application is ready for MyOS!")



        messages.put(("success", name))



    except Exception as error:

        send_log("")

        send_log("========================================")

        send_log("              BUILD FAILED")

        send_log("========================================")

        send_log(str(error))

        send_log("")

        send_log("Full log saved to:")

        send_log(str(LOG_FILE))



        messages.put(("error", str(error)))



    finally:

        messages.put(("finished", None))





def build_application():

    name = name_entry.get().strip()



    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]{0,39}", name):

        messagebox.showerror(

            "Invalid application name",

            "Start with a letter and use only letters, "

            "numbers, and underscores."

        )

        return



    code = editor.get("1.0", "end-1c")



    if not code.strip():

        messagebox.showerror(

            "Missing code",

            "Please enter some C code."

        )

        return



    make_iso = rebuild_iso.get()



    build_button.configure(state="disabled")

    name_entry.configure(state="disabled")

    editor.configure(state="disabled")



    output.configure(state="normal")

    output.delete("1.0", "end")

    output.configure(state="disabled")



    thread = threading.Thread(

        target=build_worker,

        args=(name, code, make_iso),

        daemon=True

    )



    thread.start()





def process_messages():

    try:

        while True:

            message_type, value = messages.get_nowait()



            if message_type == "log":

                output.configure(state="normal")

                output.insert("end", value + "\n")

                output.see("end")

                output.configure(state="disabled")



            elif message_type == "success":

                messagebox.showinfo(

                    "Build successful",

                    value + ".efi was added to MyOS!"

                )



            elif message_type == "error":

                messagebox.showerror(

                    "Build failed",

                    value + "\n\nFull log:\n" + str(LOG_FILE)

                )



            elif message_type == "finished":

                build_button.configure(state="normal")

                name_entry.configure(state="normal")

                editor.configure(state="normal")



    except queue.Empty:

        pass



    root.after(100, process_messages)





def clear_code():

    editor.delete("1.0", "end")

    editor.insert("1.0", STARTER_CODE)





# ==========================================

# GRAPHICAL INTERFACE

# ==========================================



root = tk.Tk()

root.title("MyOS C Application Builder")

root.geometry("1000x850")

root.minsize(700, 600)

root.configure(bg="#202735")



style = ttk.Style()

style.theme_use("clam")



style.configure(

    "TLabel",

    background="#202735",

    foreground="white",

    font=("Segoe UI", 10)

)



style.configure(

    "TButton",

    font=("Segoe UI", 10, "bold"),

    padding=8

)



style.configure(

    "TCheckbutton",

    background="#202735",

    foreground="white"

)



# Title.



tk.Label(

    root,

    text="MyOS C APPLICATION BUILDER",

    font=("Segoe UI", 22, "bold"),

    bg="#202735",

    fg="#62c6ff"

).pack(pady=(15, 5))



tk.Label(

    root,

    text="Write C code and compile it into a MyOS UEFI application",

    font=("Segoe UI", 10),

    bg="#202735",

    fg="#c5d1df"

).pack(pady=(0, 15))



# Application name and build button.



top = tk.Frame(root, bg="#202735")

top.pack(fill="x", padx=20)



tk.Label(

    top,

    text="Application name:",

    bg="#202735",

    fg="white",

    font=("Segoe UI", 11, "bold")

).pack(side="left")



name_entry = ttk.Entry(

    top,

    width=22,

    font=("Segoe UI", 11)

)



name_entry.pack(side="left", padx=10)

name_entry.insert(0, "MyFirstApp")



build_button = ttk.Button(

    top,

    text="BUILD APPLICATION",

    command=build_application

)



build_button.pack(side="right", padx=5)



# Code editor heading.



tk.Label(

    root,

    text="C SOURCE CODE",

    font=("Segoe UI", 12, "bold"),

    bg="#202735",

    fg="#62c6ff"

).pack(anchor="w", padx=20, pady=(15, 5))



# Code editor.



editor_frame = tk.Frame(root, bg="#202735")

editor_frame.pack(fill="both", expand=True, padx=20)



editor = tk.Text(

    editor_frame,

    font=("Consolas", 11),

    bg="#111820",

    fg="#e6edf3",

    insertbackground="white",

    selectbackground="#315b80",

    wrap="none",

    undo=True,

    padx=10,

    pady=10

)



scroll_y = ttk.Scrollbar(

    editor_frame,

    orient="vertical",

    command=editor.yview

)



scroll_x = ttk.Scrollbar(

    editor_frame,

    orient="horizontal",

    command=editor.xview

)



editor.configure(

    yscrollcommand=scroll_y.set,

    xscrollcommand=scroll_x.set

)



editor.grid(row=0, column=0, sticky="nsew")

scroll_y.grid(row=0, column=1, sticky="ns")

scroll_x.grid(row=1, column=0, sticky="ew")



editor_frame.rowconfigure(0, weight=1)

editor_frame.columnconfigure(0, weight=1)



editor.insert("1.0", STARTER_CODE)



# Options.



options = tk.Frame(root, bg="#202735")

options.pack(fill="x", padx=20, pady=10)



rebuild_iso = tk.BooleanVar(value=True)



ttk.Checkbutton(

    options,

    text="Rebuild ISO after compiling",

    variable=rebuild_iso

).pack(side="left")



ttk.Button(

    options,

    text="Clear Editor",

    command=clear_code

).pack(side="right")



# Output heading.



tk.Label(

    root,

    text="BUILD OUTPUT",

    font=("Segoe UI", 11, "bold"),

    bg="#202735",

    fg="#62c6ff"

).pack(anchor="w", padx=20, pady=(5, 4))



# Output window.



output_frame = tk.Frame(root, bg="#202735")

output_frame.pack(

    fill="both",

    expand=False,

    padx=20,

    pady=(0, 15)

)



output = tk.Text(

    output_frame,

    height=13,

    font=("Consolas", 9),

    bg="#111820",

    fg="#b9e8c5",

    state="disabled",

    wrap="word",

    padx=8,

    pady=8

)



output_scroll = ttk.Scrollbar(

    output_frame,

    orient="vertical",

    command=output.yview

)



output.configure(yscrollcommand=output_scroll.set)



output.pack(side="left", fill="both", expand=True)

output_scroll.pack(side="right", fill="y")



# Log file information.



tk.Label(

    root,

    text="Full log: C:\\MyOS\\MyOS_C_Builder.log",

    font=("Segoe UI", 9),

    bg="#202735",

    fg="#aab8c8"

).pack(anchor="w", padx=20, pady=(0, 8))



root.after(100, process_messages)



root.mainloop()
