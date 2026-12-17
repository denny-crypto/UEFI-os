#include <Uefi.h>

#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseMemoryLib.h>

#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>

#define MAX_VOLUMES       32
#define MAX_ENTRIES       96
#define MAX_NAME          128
#define MAX_PATH          512
#define COPY_BUFFER_SIZE  65536
#define INFO_BUFFER_SIZE  4096

extern EFI_HANDLE gImageHandle;

typedef struct {
    EFI_HANDLE Handle;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
} VOLUME;

typedef struct {
    CHAR16 Name[MAX_NAME];
    BOOLEAN IsDirectory;
} BROWSER_ENTRY;

static VOLUME gVolumes[MAX_VOLUMES];
static UINTN gVolumeCount = 0;

static UINTN StringLength(CONST CHAR16 *Text)
{
    UINTN Length = 0;
    if (Text == NULL) return 0;
    while (Text[Length] != L'\0') Length++;
    return Length;
}

static INTN StringCompare(CONST CHAR16 *A, CONST CHAR16 *B)
{
    UINTN I = 0;
    if (A == NULL || B == NULL) return (A == B) ? 0 : 1;
    while (A[I] != L'\0' && B[I] != L'\0') {
        if (A[I] != B[I]) return (INTN)A[I] - (INTN)B[I];
        I++;
    }
    return (INTN)A[I] - (INTN)B[I];
}

static EFI_STATUS CopyString(CHAR16 *Destination, UINTN Capacity, CONST CHAR16 *Source)
{
    UINTN I;
    if (Destination == NULL || Source == NULL || Capacity == 0) {
        return EFI_INVALID_PARAMETER;
    }
    for (I = 0; Source[I] != L'\0'; I++) {
        if (I + 1 >= Capacity) {
            Destination[0] = L'\0';
            return EFI_BUFFER_TOO_SMALL;
        }
        Destination[I] = Source[I];
    }
    Destination[I] = L'\0';
    return EFI_SUCCESS;
}

static EFI_STATUS AppendString(CHAR16 *Destination, UINTN Capacity, CONST CHAR16 *Source)
{
    UINTN Length;
    if (Destination == NULL || Source == NULL || Capacity == 0) {
        return EFI_INVALID_PARAMETER;
    }
    Length = StringLength(Destination);
    if (Length >= Capacity) return EFI_BUFFER_TOO_SMALL;
    return CopyString(Destination + Length, Capacity - Length, Source);
}

static VOID WaitForKey(VOID)
{
    UINTN Index;
    gBS->WaitForEvent(1, &gST->ConIn->WaitForKey, &Index);
}

static EFI_INPUT_KEY ReadKey(VOID)
{
    EFI_INPUT_KEY Key;
    ZeroMem(&Key, sizeof(Key));
    WaitForKey();
    gST->ConIn->ReadKeyStroke(gST->ConIn, &Key);
    return Key;
}

static VOID Pause(VOID)
{
    Print(L"\nPress any key to continue...");
    ReadKey();
}

static BOOLEAN IsEfiFile(CONST CHAR16 *Name)
{
    UINTN Length = StringLength(Name);
    if (Length < 4) {
        return FALSE;
    }

    return (BOOLEAN)(
        Name[Length - 4] == L'.' &&
        (Name[Length - 3] == L'e' || Name[Length - 3] == L'E') &&
        (Name[Length - 2] == L'f' || Name[Length - 2] == L'F') &&
        (Name[Length - 1] == L'i' || Name[Length - 1] == L'I')
    );
}

static EFI_STATUS RefreshVolumes(VOID)
{
    EFI_STATUS Status;
    EFI_HANDLE *Handles = NULL;
    UINTN HandleCount = 0;
    UINTN I;

    gVolumeCount = 0;

    Status = gBS->LocateHandleBuffer(
        ByProtocol,
        &gEfiSimpleFileSystemProtocolGuid,
        NULL,
        &HandleCount,
        &Handles
    );

    if (EFI_ERROR(Status)) {
        return Status;
    }

    for (I = 0; I < HandleCount && gVolumeCount < MAX_VOLUMES; I++) {
        EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;

        Status = gBS->OpenProtocol(
            Handles[I],
            &gEfiSimpleFileSystemProtocolGuid,
            (VOID **)&Fs,
            gImageHandle,
            NULL,
            EFI_OPEN_PROTOCOL_GET_PROTOCOL
        );

        if (!EFI_ERROR(Status) && Fs != NULL) {
            gVolumes[gVolumeCount].Handle = Handles[I];
            gVolumes[gVolumeCount].Fs = Fs;
            gVolumeCount++;
        }
    }

    if (Handles != NULL) {
        gBS->FreePool(Handles);
    }

    return gVolumeCount ? EFI_SUCCESS : EFI_NOT_FOUND;
}

static EFI_STATUS OpenVolumeRoot(UINTN VolumeIndex, EFI_FILE_PROTOCOL **Root)
{
    if (VolumeIndex >= gVolumeCount || Root == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    return gVolumes[VolumeIndex].Fs->OpenVolume(
        gVolumes[VolumeIndex].Fs,
        Root
    );
}

static EFI_STATUS OpenDirectory(
    EFI_FILE_PROTOCOL *Root,
    CONST CHAR16 *Path,
    EFI_FILE_PROTOCOL **Directory
)
{
    if (Root == NULL || Directory == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    if (Path == NULL || Path[0] == L'\0' || StringCompare(Path, L"\\") == 0) {
        return Root->Open(
            Root,
            Directory,
            (CHAR16 *)L"\\",
            EFI_FILE_MODE_READ,
            EFI_FILE_DIRECTORY
        );
    }

    return Root->Open(
        Root,
        Directory,
        (CHAR16 *)Path,
        EFI_FILE_MODE_READ,
        EFI_FILE_DIRECTORY
    );
}

static VOID PrintVolumeSummary(UINTN Index)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *Root = NULL;
    EFI_FILE_INFO *Info = NULL;
    UINTN Count = 0;
    UINTN I;

    Print(L"[%u] UEFI volume - ", (UINT32)(Index + 1));

    Status = OpenVolumeRoot(Index, &Root);
    if (EFI_ERROR(Status)) {
        Print(L"(cannot open)\n");
        return;
    }

    Status = gBS->AllocatePool(
        EfiBootServicesData,
        INFO_BUFFER_SIZE,
        (VOID **)&Info
    );

    if (EFI_ERROR(Status)) {
        Print(L"(no memory)\n");
        Root->Close(Root);
        return;
    }

    for (I = 0; I < 5; I++) {
        UINTN Size = INFO_BUFFER_SIZE;

        Status = Root->Read(Root, &Size, Info);
        if (EFI_ERROR(Status) || Size == 0) {
            break;
        }

        if (Info->FileName[0] == L'\0') {
            break;
        }

        if (Count == 0) {
            Print(L"Root: ");
        } else {
            Print(L", ");
        }

        Print(L"%s", Info->FileName);
        Count++;
    }

    if (Count == 0) {
        Print(L"(empty root)");
    }

    Print(L"\n");
    gBS->FreePool(Info);
    Root->Close(Root);
}

static INTN SelectVolume(CONST CHAR16 *Title)
{
    EFI_INPUT_KEY Key;
    UINTN Selected = 0;
    UINTN I;

    if (EFI_ERROR(RefreshVolumes())) {
        Print(L"\nNo UEFI-readable FAT filesystem volumes were found.\n");
        Pause();
        return -1;
    }

    while (TRUE) {
        gST->ConOut->ClearScreen(gST->ConOut);
        Print(L"========================================\n");
        Print(L"             %s\n", Title);
        Print(L"========================================\n\n");
        Print(L"Use UP/DOWN and ENTER. ESC cancels.\n\n");

        for (I = 0; I < gVolumeCount; I++) {
            if (I == Selected) {
                Print(L"> ");
            } else {
                Print(L"  ");
            }

            PrintVolumeSummary(I);
        }

        Key = ReadKey();

        if (Key.ScanCode == SCAN_UP) {
            if (Selected > 0) {
                Selected--;
            }
        } else if (Key.ScanCode == SCAN_DOWN) {
            if (Selected + 1 < gVolumeCount) {
                Selected++;
            }
        } else if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
            return (INTN)Selected;
        } else if (Key.ScanCode == SCAN_ESC) {
            return -1;
        }
    }
}

static EFI_STATUS EnsureDirectory(
    EFI_FILE_PROTOCOL *Root,
    CONST CHAR16 *Path
)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *Directory = NULL;

    Status = Root->Open(
        Root,
        &Directory,
        (CHAR16 *)Path,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        EFI_FILE_DIRECTORY
    );

    if (!EFI_ERROR(Status) && Directory != NULL) {
        Directory->Close(Directory);
    }

    return Status;
}

static EFI_STATUS EnsureMyOsDirectories(EFI_FILE_PROTOCOL *Root)
{
    EFI_STATUS Status;

    Status = EnsureDirectory(Root, L"\\EFI");
    if (EFI_ERROR(Status)) return Status;

    Status = EnsureDirectory(Root, L"\\EFI\\BOOT");
    if (EFI_ERROR(Status)) return Status;

    Status = EnsureDirectory(Root, L"\\EFI\\APPS");
    if (EFI_ERROR(Status)) return Status;

    return EFI_SUCCESS;
}

static EFI_STATUS CopyFileBetweenVolumes(
    UINTN SourceVolume,
    CONST CHAR16 *SourcePath,
    UINTN DestinationVolume,
    CONST CHAR16 *DestinationPath
)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *SourceRoot = NULL;
    EFI_FILE_PROTOCOL *DestinationRoot = NULL;
    EFI_FILE_PROTOCOL *SourceFile = NULL;
    EFI_FILE_PROTOCOL *DestinationFile = NULL;
    VOID *Buffer = NULL;
    UINTN ReadSize;
    UINTN WriteSize;

    if (SourceVolume >= gVolumeCount ||
        DestinationVolume >= gVolumeCount ||
        SourcePath == NULL ||
        DestinationPath == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    Status = OpenVolumeRoot(SourceVolume, &SourceRoot);
    if (EFI_ERROR(Status)) goto Cleanup;

    Status = OpenVolumeRoot(DestinationVolume, &DestinationRoot);
    if (EFI_ERROR(Status)) goto Cleanup;

    Status = SourceRoot->Open(
        SourceRoot,
        &SourceFile,
        (CHAR16 *)SourcePath,
        EFI_FILE_MODE_READ,
        0
    );
    if (EFI_ERROR(Status)) goto Cleanup;

    /*
       Remove an older destination file first. Delete() closes the file
       handle as part of the UEFI file protocol.
    */
    Status = DestinationRoot->Open(
        DestinationRoot,
        &DestinationFile,
        (CHAR16 *)DestinationPath,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
        0
    );

    if (!EFI_ERROR(Status) && DestinationFile != NULL) {
        DestinationFile->Delete(DestinationFile);
        DestinationFile = NULL;
    }

    Status = DestinationRoot->Open(
        DestinationRoot,
        &DestinationFile,
        (CHAR16 *)DestinationPath,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
        0
    );
    if (EFI_ERROR(Status)) goto Cleanup;

    Status = gBS->AllocatePool(
        EfiBootServicesData,
        COPY_BUFFER_SIZE,
        &Buffer
    );
    if (EFI_ERROR(Status)) goto Cleanup;

    SourceFile->SetPosition(SourceFile, 0);

    while (TRUE) {
        ReadSize = COPY_BUFFER_SIZE;
        Status = SourceFile->Read(SourceFile, &ReadSize, Buffer);

        if (EFI_ERROR(Status)) goto Cleanup;
        if (ReadSize == 0) break;

        WriteSize = ReadSize;
        Status = DestinationFile->Write(
            DestinationFile,
            &WriteSize,
            Buffer
        );

        if (EFI_ERROR(Status)) goto Cleanup;
        if (WriteSize != ReadSize) {
            Status = EFI_DEVICE_ERROR;
            goto Cleanup;
        }
    }

    DestinationFile->Flush(DestinationFile);
    Status = EFI_SUCCESS;

Cleanup:
    if (Buffer != NULL) {
        gBS->FreePool(Buffer);
    }
    if (SourceFile != NULL) {
        SourceFile->Close(SourceFile);
    }
    if (DestinationFile != NULL) {
        DestinationFile->Close(DestinationFile);
    }
    if (SourceRoot != NULL) {
        SourceRoot->Close(SourceRoot);
    }
    if (DestinationRoot != NULL) {
        DestinationRoot->Close(DestinationRoot);
    }

    return Status;
}

static EFI_STATUS InstallMyOS(UINTN SourceVolume, UINTN DestinationVolume)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *DestinationRoot = NULL;

    if (SourceVolume == DestinationVolume) {
        return EFI_INVALID_PARAMETER;
    }

    Status = OpenVolumeRoot(DestinationVolume, &DestinationRoot);
    if (EFI_ERROR(Status)) return Status;

    Status = EnsureMyOsDirectories(DestinationRoot);
    DestinationRoot->Close(DestinationRoot);

    if (EFI_ERROR(Status)) return Status;

    Print(L"\nCopying BOOTX64.EFI...\n");
    Status = CopyFileBetweenVolumes(
        SourceVolume,
        L"\\EFI\\BOOT\\BOOTX64.EFI",
        DestinationVolume,
        L"\\EFI\\BOOT\\BOOTX64.EFI"
    );

    if (EFI_ERROR(Status)) return Status;

    Print(L"Copying MyOS.dcf...\n");
    Status = CopyFileBetweenVolumes(
        SourceVolume,
        L"\\EFI\\BOOT\\MyOS.dcf",
        DestinationVolume,
        L"\\EFI\\BOOT\\MyOS.dcf"
    );

    return Status;
}

static VOID RemoveLastPathPart(CHAR16 *Path)
{
    UINTN Length = StringLength(Path);
    INTN I;

    if (Length == 0 || StringCompare(Path, L"\\") == 0) {
        CopyString(Path, MAX_PATH, L"\\");
        return;
    }

    for (I = (INTN)Length - 1; I >= 0; I--) {
        if (Path[I] == L'\\') {
            if (I == 0) {
                Path[1] = L'\0';
            } else {
                Path[I] = L'\0';
            }
            return;
        }
    }

    CopyString(Path, MAX_PATH, L"\\");
}

static EFI_STATUS AppendPath(
    CHAR16 *Path,
    UINTN PathCapacity,
    CONST CHAR16 *Name
)
{
    UINTN Length = StringLength(Path);

    if (Length + StringLength(Name) + 2 >= PathCapacity) {
        return EFI_BUFFER_TOO_SMALL;
    }

    if (Length == 0) {
        CopyString(Path, PathCapacity, L"\\");
        Length = 1;
    }

    if (Path[Length - 1] != L'\\') {
        AppendString(Path, PathCapacity, L"\\");
    }

    return AppendString(Path, PathCapacity, Name);
}

static EFI_STATUS ReadDirectoryEntries(
    EFI_FILE_PROTOCOL *Root,
    CONST CHAR16 *Path,
    BROWSER_ENTRY *Entries,
    UINTN *EntryCount
)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *Directory = NULL;
    EFI_FILE_INFO *Info = NULL;
    UINTN Count = 0;

    *EntryCount = 0;

    Status = OpenDirectory(Root, Path, &Directory);
    if (EFI_ERROR(Status)) return Status;

    Status = gBS->AllocatePool(
        EfiBootServicesData,
        INFO_BUFFER_SIZE,
        (VOID **)&Info
    );

    if (EFI_ERROR(Status)) {
        Directory->Close(Directory);
        return Status;
    }

    if (StringCompare(Path, L"\\") != 0) {
        CopyString(Entries[Count].Name, MAX_NAME, L"..");
        Entries[Count].IsDirectory = TRUE;
        Count++;
    }

    Directory->SetPosition(Directory, 0);

    while (Count < MAX_ENTRIES) {
        UINTN Size = INFO_BUFFER_SIZE;

        Status = Directory->Read(Directory, &Size, Info);
        if (EFI_ERROR(Status) || Size == 0) {
            break;
        }

        if (Info->FileName[0] == L'\0' ||
            StringCompare(Info->FileName, L".") == 0 ||
            StringCompare(Info->FileName, L"..") == 0) {
            continue;
        }

        CopyString(Entries[Count].Name, MAX_NAME, Info->FileName);
        Entries[Count].IsDirectory =
            (BOOLEAN)((Info->Attribute & EFI_FILE_DIRECTORY) != 0);
        Count++;
    }

    gBS->FreePool(Info);
    Directory->Close(Directory);

    *EntryCount = Count;
    return EFI_SUCCESS;
}

static EFI_STATUS BrowseForEfiFile(
    UINTN SourceVolume,
    CHAR16 *SelectedPath,
    UINTN SelectedPathCapacity
)
{
    EFI_STATUS Status;
    EFI_FILE_PROTOCOL *Root = NULL;
    CHAR16 CurrentPath[MAX_PATH];
    BROWSER_ENTRY *Entries = NULL;
    UINTN EntryCount;
    UINTN Selected = 0;
    UINTN I;
    EFI_INPUT_KEY Key;

    if (SelectedPath == NULL || SelectedPathCapacity < MAX_PATH) {
        return EFI_INVALID_PARAMETER;
    }

    CopyString(CurrentPath, MAX_PATH, L"\\");

    Status = OpenVolumeRoot(SourceVolume, &Root);
    if (EFI_ERROR(Status)) return Status;

    Status = gBS->AllocatePool(
        EfiBootServicesData,
        sizeof(BROWSER_ENTRY) * MAX_ENTRIES,
        (VOID **)&Entries
    );

    if (EFI_ERROR(Status)) {
        Root->Close(Root);
        return Status;
    }

    while (TRUE) {
        Status = ReadDirectoryEntries(
            Root,
            CurrentPath,
            Entries,
            &EntryCount
        );

        if (EFI_ERROR(Status)) {
            break;
        }

        if (EntryCount == 0) {
            Selected = 0;
        } else if (Selected >= EntryCount) {
            Selected = EntryCount - 1;
        }

        gST->ConOut->ClearScreen(gST->ConOut);
        Print(L"========================================\n");
        Print(L"          SELECT EFI APPLICATION\n");
        Print(L"========================================\n");
        Print(L"Drive %u   Path: %s\n\n", (UINT32)(SourceVolume + 1), CurrentPath);
        Print(L"UP/DOWN = select, ENTER = open/select, BACKSPACE = parent, ESC = cancel\n\n");

        if (EntryCount == 0) {
            Print(L"(This folder is empty)\n");
        }

        for (I = 0; I < EntryCount; I++) {
            if (I == Selected) Print(L"> ");
            else Print(L"  ");

            if (Entries[I].IsDirectory) {
                Print(L"[DIR]  %s\n", Entries[I].Name);
            } else {
                Print(L"       %s\n", Entries[I].Name);
            }
        }

        Key = ReadKey();

        if (Key.ScanCode == SCAN_ESC) {
            Status = EFI_ABORTED;
            break;
        }

        if (Key.ScanCode == SCAN_UP) {
            if (Selected > 0) Selected--;
            continue;
        }

        if (Key.ScanCode == SCAN_DOWN) {
            if (Selected + 1 < EntryCount) Selected++;
            continue;
        }

        if (Key.UnicodeChar == 0x0008) {
            RemoveLastPathPart(CurrentPath);
            Selected = 0;
            continue;
        }

        if (Key.UnicodeChar == CHAR_CARRIAGE_RETURN && EntryCount > 0) {
            if (StringCompare(Entries[Selected].Name, L"..") == 0) {
                RemoveLastPathPart(CurrentPath);
                Selected = 0;
                continue;
            }

            if (Entries[Selected].IsDirectory) {
                Status = AppendPath(
                    CurrentPath,
                    MAX_PATH,
                    Entries[Selected].Name
                );

                if (EFI_ERROR(Status)) {
                    Print(L"\nPath is too long.");
                    Pause();
                }

                Selected = 0;
                continue;
            }

            if (!IsEfiFile(Entries[Selected].Name)) {
                Print(L"\nPlease select a .efi file.");
                Pause();
                continue;
            }

            CopyString(SelectedPath, SelectedPathCapacity, CurrentPath);
            Status = AppendPath(
                SelectedPath,
                SelectedPathCapacity,
                Entries[Selected].Name
            );
            break;
        }
    }

    gBS->FreePool(Entries);
    Root->Close(Root);
    return Status;
}

static VOID AddApplication(VOID)
{
    INTN Source;
    INTN Destination;
    EFI_STATUS Status;
    CHAR16 SourcePath[MAX_PATH];
    CHAR16 DestinationPath[MAX_PATH];
    CHAR16 *FileName;
    UINTN I;

    Source = SelectVolume(L"SELECT SOURCE DRIVE");
    if (Source < 0) return;

    Status = BrowseForEfiFile((UINTN)Source, SourcePath, MAX_PATH);
    if (EFI_ERROR(Status)) {
        if (Status != EFI_ABORTED) {
            Print(L"\nCould not browse source drive: %r\n", Status);
            Pause();
        }
        return;
    }

    Destination = SelectVolume(L"SELECT 1 GB MYOS DRIVE");
    if (Destination < 0) return;

    if (Source == Destination) {
        Print(L"\nSource and destination must be different drives.\n");
        Pause();
        return;
    }

    FileName = SourcePath;
    for (I = 0; SourcePath[I] != L'\0'; I++) {
        if (SourcePath[I] == L'\\') {
            FileName = &SourcePath[I + 1];
        }
    }

    CopyString(DestinationPath, MAX_PATH, L"\\EFI\\APPS\\");
    AppendString(DestinationPath, MAX_PATH, FileName);

    {
        EFI_FILE_PROTOCOL *Root = NULL;

        Status = OpenVolumeRoot((UINTN)Destination, &Root);
        if (EFI_ERROR(Status)) {
            Print(L"\nCould not open destination drive: %r\n", Status);
            Pause();
            return;
        }

        Status = EnsureDirectory(Root, L"\\EFI");
        if (!EFI_ERROR(Status)) {
            Status = EnsureDirectory(Root, L"\\EFI\\APPS");
        }

        Root->Close(Root);
    }

    if (EFI_ERROR(Status)) {
        Print(L"\nCould not create EFI\\APPS: %r\n", Status);
        Pause();
        return;
    }

    Print(L"\nCopying %s to EFI\\APPS...\n", FileName);
    Status = CopyFileBetweenVolumes(
        (UINTN)Source,
        SourcePath,
        (UINTN)Destination,
        DestinationPath
    );

    if (EFI_ERROR(Status)) {
        Print(L"\nApplication copy failed: %r\n", Status);
    } else {
        Print(L"\nApplication copied successfully.\n");
        Print(L"Destination: %s\n", DestinationPath);
        Print(L"\nNOTE: The current MyOS kernel loads apps from MyOS.dcf.\n");
        Print(L"Copying an app to EFI\\APPS does not add it to that archive.\n");
    }

    Pause();
}

static VOID InstallMyOSMenu(VOID)
{
    INTN Source;
    INTN Destination;
    EFI_STATUS Status;

    Source = SelectVolume(L"SELECT SOURCE DRIVE (MYOS ISO)");
    if (Source < 0) return;

    Destination = SelectVolume(L"SELECT DESTINATION (1 GB DRIVE)");
    if (Destination < 0) return;

    if (Source == Destination) {
        Print(L"\nChoose two different drives.\n");
        Pause();
        return;
    }

    gST->ConOut->ClearScreen(gST->ConOut);
    Print(L"Installing MyOS to volume %u...\n\n", (UINT32)(Destination + 1));

    Status = InstallMyOS((UINTN)Source, (UINTN)Destination);

    if (EFI_ERROR(Status)) {
        Print(L"\nMyOS installation failed: %r\n", Status);
        Print(L"Check that the source drive contains:\n");
        Print(L"  EFI\\BOOT\\BOOTX64.EFI\n");
        Print(L"  EFI\\BOOT\\MyOS.dcf\n");
    } else {
        Print(L"\nMyOS files copied successfully!\n");
        Print(L"Destination contains:\n");
        Print(L"  EFI\\BOOT\\BOOTX64.EFI\n");
        Print(L"  EFI\\BOOT\\MyOS.dcf\n");
        Print(L"\nYou can now try booting the VM from the 1 GB drive.\n");
    }

    Pause();
}

static VOID BrowseFilesMenu(VOID)
{
    INTN Volume;
    EFI_STATUS Status;
    CHAR16 SelectedPath[MAX_PATH];

    Volume = SelectVolume(L"SELECT DRIVE TO BROWSE");
    if (Volume < 0) return;

    Status = BrowseForEfiFile((UINTN)Volume, SelectedPath, MAX_PATH);

    if (Status == EFI_SUCCESS) {
        Print(L"\nSelected file:\n%s\n", SelectedPath);
    } else if (Status != EFI_ABORTED) {
        Print(L"\nBrowser error: %r\n", Status);
    }

    Pause();
}

EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_INPUT_KEY Key;

    (VOID)ImageHandle;
    (VOID)SystemTable;

    while (TRUE) {
        gST->ConOut->ClearScreen(gST->ConOut);

        Print(L"========================================\n");
        Print(L"          MYOS FILE EXPLORER\n");
        Print(L"========================================\n\n");
        Print(L"[1] Install MyOS onto a drive\n");
        Print(L"[2] Add an EFI application to EFI\\APPS\n");
        Print(L"[3] Browse drives and for EFI applications\n");
        Print(L"[4] Exit\n\n");
        Print(L"Press 1, 2, 3, or 4.\n");

        Key = ReadKey();

        if (Key.UnicodeChar == L'1') {
            InstallMyOSMenu();
        } else if (Key.UnicodeChar == L'2') {
            AddApplication();
        } else if (Key.UnicodeChar == L'3') {
            BrowseFilesMenu();
        } else if (Key.UnicodeChar == L'4' || Key.ScanCode == SCAN_ESC) {
            return EFI_SUCCESS;
        }
    }
}
