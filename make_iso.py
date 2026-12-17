
import os
import shutil
import pycdlib

from pyfatfs.PyFat import PyFat
from pyfatfs.PyFatFS import PyFatFS

BOOTLOADER = r"C:\MyOS\BootImage\EFI\BOOT\BOOTX64.EFI"
KERNEL = r"C:\MyOS\BootImage\EFI\BOOT\MyOSKernel.efi"
ARCHIVE = r"C:\MyOS\BootImage\EFI\BOOT\MyOS.dcf"

BOOT_IMAGE = r"C:\MyOS\MyOS_EFI.img"
OUTPUT_ISO = r"C:\MyOS\MyOS.iso"

IMAGE_SIZE = 64 * 1024 * 1024


def copy_to_fat(filesystem, source, destination):
    with open(source, "rb") as src:
        with filesystem.openbin(destination, "w") as dst:
            shutil.copyfileobj(src, dst)


def create_fat_image():
    print("Creating FAT32 EFI image...")

    if os.path.exists(BOOT_IMAGE):
        os.remove(BOOT_IMAGE)

    with open(BOOT_IMAGE, "wb") as f:
        f.truncate(IMAGE_SIZE)

    fat = PyFat()

    try:
        fat.mkfs(
            BOOT_IMAGE,
            fat_type=32,
            size=IMAGE_SIZE,
            label="MYOSBOOT"
        )
    finally:
        fat.close()

    filesystem = PyFatFS(
        BOOT_IMAGE,
        preserve_case=True
    )

    try:
        filesystem.makedir("/EFI", recreate=True)
        filesystem.makedir("/EFI/BOOT", recreate=True)

        print("Copying bootloader...")
        copy_to_fat(
            filesystem,
            BOOTLOADER,
            "/EFI/BOOT/BOOTX64.EFI"
        )

        print("Copying kernel...")
        copy_to_fat(
            filesystem,
            KERNEL,
            "/EFI/BOOT/MyOSKernel.efi"
        )

        print("Copying DCF5 archive...")
        copy_to_fat(
            filesystem,
            ARCHIVE,
            "/EFI/BOOT/MyOS.dcf"
        )

    finally:
        filesystem.close()

    print("FAT32 image completed!")


def create_iso():
    print("Creating UEFI ISO...")

    iso = pycdlib.PyCdlib()

    try:
        iso.new(
            interchange_level=3,
            joliet=3,
            vol_ident="MYOS"
        )

        iso.add_directory("/EFI")
        iso.add_directory("/EFI/BOOT")

        iso.add_file(
            BOOTLOADER,
            iso_path="/EFI/BOOT/BOOTX64.EFI;1"
        )

        iso.add_file(
            KERNEL,
            iso_path="/EFI/BOOT/MYOSKER.EFI;1"
        )

        iso.add_file(
            BOOT_IMAGE,
            iso_path="/EFI/BOOT/BOOT.IMG;1"
        )

        iso.add_eltorito(
            "/EFI/BOOT/BOOT.IMG;1",
            boot_load_size=1,
            platform_id=0xEF,
            efi=True,
            media_name="noemul"
        )

        if os.path.exists(OUTPUT_ISO):
            os.remove(OUTPUT_ISO)

        iso.write(OUTPUT_ISO)

    finally:
        iso.close()

    print()
    print("MYOS ISO CREATED!")
    print("Location:", OUTPUT_ISO)
    print(
        "Size:",
        round(os.path.getsize(OUTPUT_ISO) / 1024 / 1024, 2),
        "MB"
    )


def main():
    for path in (BOOTLOADER, KERNEL, ARCHIVE):
        if not os.path.isfile(path):
            raise FileNotFoundError(path)

    create_fat_image()
    create_iso()


if __name__ == "__main__":
    main()


