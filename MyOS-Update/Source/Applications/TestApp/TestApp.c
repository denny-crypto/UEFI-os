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
    Print(L"       MYOS TEST APPLICATION\n");
    Print(L"====================================\n\n");

    Print(L"Hello from a separate UEFI program!\n");
    Print(L"This application was launched by MyOS.\n\n");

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