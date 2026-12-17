#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>

EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable
)
{
    Print(L"Hello from MyOS!\n");
    Print(L"Built directly from Command Prompt.\n");

    Print(L"\nPress any key to exit...\n");
    SystemTable->ConIn->ReadKeyStroke(
        SystemTable->ConIn,
        &(EFI_INPUT_KEY){0}
    );

    return EFI_SUCCESS;
}