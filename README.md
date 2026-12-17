# UEFI-os
this is a simple os that runs .efi files. to change efi files or make new must have VS2026 Developer Command Prompt and do all commands thar. the edk2 folder must be cloded into the main folder with:git clone https://github.com/tianocore/edk2.git edk2. the main folder whitch is what everything shold be in should be called MyOS.
#how to put on drive
to put on drive just copy all of the contens of bootimage but not the dir of bootimage.
than boot
#update kernal
to change kernal edit kernal.c in kernal. then run thes commands:
cd /d C:\MyOS\edk2
edksetup.bat
build -a X64 -t VS2026 -b DEBUG -p MyOS\Bootloader\Bootloader.dsc
#make apps
to make apps make a c program built with the main part called UefiMain.
make a inf file and put this in here:
[Defines]
  INF_VERSION    = 0x00010005
  BASE_NAME      = app
  FILE_GUID      = 12345678-1234-1234-1234-123456789ABC
  MODULE_TYPE    = UEFI_APPLICATION
  VERSION_STRING = 1.0
  ENTRY_POINT    = UefiMain

[Sources]
  {app name replace with c program file name}.c


[Packages]
  MdePkg/MdePkg.dec

[LibraryClasses]
  UefiApplicationEntryPoint
  UefiLib
  UefiBootServicesTableLib
open edk2\MyOS\Bootloader\Bootloader.dsc and add the path to your inf file to [Components]
then run :
cd /d C:\MyOS\edk2
edksetup.bat
build -a X64 -t VS2026 -b DEBUG -p MyOS\Bootloader\Bootloader.dsc -m "C:{other parts to path}\MyOS\my_apps\{name of inf file}.inf"
then run :
copy C:{other parts to path}\MyOS\edk2\Build\MyOS\DEBUG_VS2026\X64\{(name of efi file}.efi C:{other parts to path}\MyOS\DCFRoot(this_is_os_dir)\APPS
then remake .dcf
#remake .dcf
run thes:
py -3 "dcf5.py" create "C:\MyOS\DCFRoot" "C:\MyOS\BootImage(copy_this_to_usb)\EFI\BOOT\MyOS.dcf"
py -3 "dcf5.py" verify "C:\MyOS\BootImage(copy_this_to_usb)\EFI\BOOT\MyOS.dcf"
