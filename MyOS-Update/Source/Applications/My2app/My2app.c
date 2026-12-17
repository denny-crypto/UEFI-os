#include <Uefi.h>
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

    Print(L"\n");
    Print(L"====================================\n");
    Print(L"       MYOS CUSTOM APPLICATION\n");
    Print(L"====================================\n\n");

    Print(L"Hello from your new MyOS application!\n");
    Print(L"This program was compiled from C.\n\n");

    Print(L"Press any key to return to MyOS...\n");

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
