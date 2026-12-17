
#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseMemoryLib.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>

#define MAX_VOLUMES 32
#define MAX_ENTRIES 128
#define MAX_NAME 128
#define MAX_PATH 512

typedef struct {
    CHAR16 Name[MAX_NAME];
    BOOLEAN IsDirectory;
} BROWSER_ENTRY;

extern EFI_HANDLE gImageHandle;
static EFI_HANDLE Volumes[MAX_VOLUMES];
static UINTN VolumeCount;

static BROWSER_ENTRY Entries[MAX_ENTRIES];
static UINTN EntryCount;
static UINTN Selected;

static CHAR16 CurrentPath[MAX_PATH];
static UINTN CurrentVolume;

static VOID CopyString(
    CHAR16 *Dest,
    CONST CHAR16 *Src,
    UINTN Max
)
{
    UINTN i = 0;

    while (i + 1 < Max && Src[i] != 0) {
        Dest[i] = Src[i];
        i++;
    }

    Dest[i] = 0;
}

static BOOLEAN IsEfiFile(CONST CHAR16 *Name)
{
    UINTN Length = 0;

    while (Name[Length])
        Length++;

    if (Length < 4)
        return FALSE;

    Name += Length - 4;

    return Name[0] == L'.' &&
           (Name[1] == L'e' || Name[1] == L'E') &&
           (Name[2] == L'f' || Name[2] == L'F') &&
           (Name[3] == L'i' || Name[3] == L'I');
}

static BOOLEAN IsRootPath(VOID)
{
    return CurrentPath[0] == L'\\' &&
           CurrentPath[1] == 0;
}

static EFI_STATUS GetRoot(EFI_FILE_PROTOCOL **Root)
{
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
    EFI_STATUS Status;

    Status = gBS->OpenProtocol(
        Volumes[CurrentVolume],
        &gEfiSimpleFileSystemProtocolGuid,
        (VOID **)&Fs,
        gImageHandle,
        NULL,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL
    );

    if (EFI_ERROR(Status))
        return Status;

    return Fs->OpenVolume(Fs, Root);
}

static EFI_STATUS LoadDirectory(VOID)
{
    EFI_FILE_PROTOCOL *Root;
    EFI_FILE_PROTOCOL *Directory;
    EFI_FILE_INFO *Info;
    EFI_STATUS Status;
    UINTN BufferSize = 4096;

    EntryCount = 0;
    Selected = 0;

    Status = GetRoot(&Root);

    if (EFI_ERROR(Status))
        return Status;

    Status = Root->Open(
        Root,
        &Directory,
        CurrentPath,
        EFI_FILE_MODE_READ,
        0
    );

    Root->Close(Root);

    if (EFI_ERROR(Status))
        return Status;

    Status = gBS->AllocatePool(
        EfiLoaderData,
        BufferSize,
        (VOID **)&Info
    );

    if (EFI_ERROR(Status)) {
        Directory->Close(Directory);
        return Status;
    }

    if (!IsRootPath()) {
        CopyString(
            Entries[EntryCount].Name,
            L"..",
            MAX_NAME
        );

        Entries[EntryCount].IsDirectory = TRUE;
        EntryCount++;
    }

    while (EntryCount < MAX_ENTRIES) {
        UINTN ReadSize = BufferSize;

        Status = Directory->Read(
            Directory,
            &ReadSize,
            Info
        );

        if (EFI_ERROR(Status) || ReadSize == 0)
            break;

        if (Info->FileName[0] == L'.' &&
            (Info->FileName[1] == 0 ||
             (Info->FileName[1] == L'.' &&
              Info->FileName[2] == 0)))
            continue;

        if (Info->Attribute & EFI_FILE_DIRECTORY) {
            CopyString(
                Entries[EntryCount].Name,
                Info->FileName,
                MAX_NAME
            );

            Entries[EntryCount].IsDirectory = TRUE;
            EntryCount++;
        }
        else if (IsEfiFile(Info->FileName)) {
            CopyString(
                Entries[EntryCount].Name,
                Info->FileName,
                MAX_NAME
            );

            Entries[EntryCount].IsDirectory = FALSE;
            EntryCount++;
        }
    }

    gBS->FreePool(Info);
    Directory->Close(Directory);

    return EFI_SUCCESS;
}

static VOID GoUp(VOID)
{
    UINTN Length = 0;

    while (CurrentPath[Length])
        Length++;

    if (Length <= 1) {
        CurrentPath[0] = L'\\';
        CurrentPath[1] = 0;
        return;
    }

    while (Length > 1 && CurrentPath[Length - 1] != L'\\')
        Length--;

    if (Length > 1)
        Length--;

    CurrentPath[Length] = 0;
}

static VOID GoInto(CONST CHAR16 *Name)
{
    UINTN Length = 0;
    UINTN i = 0;

    if (Name[0] == L'.' && Name[1] == L'.') {
        GoUp();
        return;
    }

    while (CurrentPath[Length])
        Length++;

    if (Length > 1)
        CurrentPath[Length++] = L'\\';

    while (Name[i] && Length + 1 < MAX_PATH)
        CurrentPath[Length++] = Name[i++];

    CurrentPath[Length] = 0;
}

static EFI_STATUS FindVolumes(VOID)
{
    EFI_HANDLE *Handles;
    UINTN Count;
    EFI_STATUS Status;

    VolumeCount = 0;

    Status = gBS->LocateHandleBuffer(
        ByProtocol,
        &gEfiSimpleFileSystemProtocolGuid,
        NULL,
        &Count,
        &Handles
    );

    if (EFI_ERROR(Status))
        return Status;

    while (VolumeCount < Count &&
           VolumeCount < MAX_VOLUMES) {
        Volumes[VolumeCount] = Handles[VolumeCount];
        VolumeCount++;
    }

    gBS->FreePool(Handles);

    return EFI_SUCCESS;
}

static VOID WaitForKey(VOID)
{
    EFI_INPUT_KEY Key;
    UINTN Index;

    gBS->WaitForEvent(
        1,
        &gST->ConIn->WaitForKey,
        &Index
    );

    gST->ConIn->ReadKeyStroke(
        gST->ConIn,
        &Key
    );
}

static BOOLEAN SelectVolume(VOID)
{
    EFI_INPUT_KEY Key;
    UINTN Index;
    UINTN Choice = 0;

    while (TRUE) {
        gST->ConOut->ClearScreen(gST->ConOut);

        Print(L"MYOS APP ADDER - SELECT DRIVE\n");
        Print(L"========================================\n\n");

        for (Index = 0; Index < VolumeCount; Index++) {
            Print(
                L"%s EFI Drive %u\n",
                Index == Choice ? L">" : L" ",
                (UINT32)(Index + 1)
            );
        }

        Print(L"\nUP/DOWN: Select   ENTER: Open   ESC: Exit\n");

        gBS->WaitForEvent(
            1,
            &gST->ConIn->WaitForKey,
            &Index
        );

        if (EFI_ERROR(gST->ConIn->ReadKeyStroke(
            gST->ConIn, &Key)))
            continue;

        if (Key.ScanCode == SCAN_UP && Choice > 0)
            Choice--;

        else if (Key.ScanCode == SCAN_DOWN &&
                 Choice + 1 < VolumeCount)
            Choice++;

        else if (Key.UnicodeChar == L'\r') {
            CurrentVolume = Choice;
            CurrentPath[0] = L'\\';
            CurrentPath[1] = 0;
            return TRUE;
        }

        else if (Key.ScanCode == SCAN_ESC)
            return FALSE;
    }
}

static VOID ShowSelectedFile(VOID)
{
    gST->ConOut->ClearScreen(gST->ConOut);

    Print(L"APPLICATION SELECTED\n");
    Print(L"========================================\n\n");

    Print(L"Drive %u:%s%s%s\n\n",
          (UINT32)(CurrentVolume + 1),
          CurrentPath,
          IsRootPath() ? L"" : L"\\",
          Entries[Selected].Name);

    Print(L"This EFI application has been selected.\n");
    Print(L"Import functionality is the next step.\n\n");

    Print(L"Press any key to return.");
    WaitForKey();
}

static BOOLEAN BrowseFiles(VOID)
{
    EFI_INPUT_KEY Key;
    UINTN Index;
    EFI_STATUS Status;

    Status = LoadDirectory();

    if (EFI_ERROR(Status)) {
        Print(L"Could not open directory.\n");
        WaitForKey();
        return FALSE;
    }

    while (TRUE) {
        gST->ConOut->ClearScreen(gST->ConOut);

        Print(L"MYOS APP ADDER - FILE BROWSER\n");
        Print(L"========================================\n");
        Print(L"Drive %u: %s\n\n",
              (UINT32)(CurrentVolume + 1),
              CurrentPath);

        if (EntryCount == 0)
            Print(L"No folders or EFI applications found.\n");

        for (Index = 0; Index < EntryCount; Index++) {
            Print(
                L"%s %s%s\n",
                Index == Selected ? L">" : L" ",
                Entries[Index].Name,
                Entries[Index].IsDirectory ? L"\\" : L""
            );
        }

        Print(L"\nUP/DOWN: Select   ENTER: Open/Select");
        Print(L"   ESC: Parent/Exit\n");

        gBS->WaitForEvent(
            1,
            &gST->ConIn->WaitForKey,
            &Index
        );

        if (EFI_ERROR(gST->ConIn->ReadKeyStroke(
            gST->ConIn,
            &Key
        )))
            continue;

        if (Key.ScanCode == SCAN_UP) {
            if (Selected > 0)
                Selected--;
        }
        else if (Key.ScanCode == SCAN_DOWN) {
            if (Selected + 1 < EntryCount)
                Selected++;
        }
        else if (Key.ScanCode == SCAN_ESC) {
            if (IsRootPath())
                return FALSE;

            GoUp();

            Status = LoadDirectory();

            if (EFI_ERROR(Status))
                return FALSE;
        }
        else if (Key.UnicodeChar == L'\r' &&
                 EntryCount > 0) {

            if (Entries[Selected].IsDirectory) {
                GoInto(Entries[Selected].Name);

                Status = LoadDirectory();

                if (EFI_ERROR(Status)) {
                    Print(L"Could not open folder.\n");
                    WaitForKey();
                    return FALSE;
                }
            }
            else {
                ShowSelectedFile();
            }
        }
    }
}

EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_STATUS Status;

    gImageHandle = ImageHandle;

    Status = FindVolumes();

    gST->ConOut->ClearScreen(gST->ConOut);

    Print(L"MYOS APP ADDER\n");
    Print(L"========================================\n\n");

    if (EFI_ERROR(Status) || VolumeCount == 0) {
        Print(L"No EFI filesystem volumes found.\n");
        Print(L"Press any key to exit.\n");
        WaitForKey();
        return EFI_SUCCESS;
    }

    if (SelectVolume()) {
        BrowseFiles();
    }

    return EFI_SUCCESS;
}
