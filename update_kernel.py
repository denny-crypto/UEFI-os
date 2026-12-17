
from pathlib import Path

KERNEL = Path(r"C:\MyOS\edk2\MyOS\Kernel\kernel.c")

source = KERNEL.read_text(encoding="utf-8-sig")

marker = """/* =====================================
   MAIN UEFI APPLICATION
   ===================================== */"""

if marker not in source:
    raise SystemExit("ERROR: Could not find the main section. No changes made.")

if "RunApplicationMenu" in source:
    raise SystemExit("Launcher code already exists. No changes made.")

replacement = r'''
/* =====================================
   MYOS UEFI APPLICATION LAUNCHER
   ===================================== */

static BOOLEAN AsciiEqualIgnoreCase(CONST CHAR8 *A, CONST CHAR8 *B)
{
    while (*A != '\0' && *B != '\0') {
        CHAR8 X = *A;
        CHAR8 Y = *B;

        if (X >= 'A' && X <= 'Z') X = (CHAR8)(X + 32);
        if (Y >= 'A' && Y <= 'Z') Y = (CHAR8)(Y + 32);

        if (X != Y) return FALSE;

        A++;
        B++;
    }

    return (*A == '\0' && *B == '\0');
}

static BOOLEAN IsKernelApplication(CONST CHAR8 *Name)
{
    return AsciiEqualIgnoreCase(Name, "SYSTEM/MyOSKernel.efi");
}

static UINT32 CountApplications(
    DCF5_FILE_INFO *Files,
    UINT32 FileCount
)
{
    UINT32 Count = 0;

    for (UINT32 i = 0; i < FileCount; i++) {
        if (IsEfiApplication(Files[i].Name) &&
            !IsKernelApplication(Files[i].Name)) {
            Count++;
        }
    }

    return Count;
}

static DCF5_FILE_INFO *GetApplication(
    DCF5_FILE_INFO *Files,
    UINT32 FileCount,
    UINT32 RequestedIndex
)
{
    UINT32 Count = 0;

    for (UINT32 i = 0; i < FileCount; i++) {
        if (IsEfiApplication(Files[i].Name) &&
            !IsKernelApplication(Files[i].Name)) {

            if (Count == RequestedIndex) {
                return &Files[i];
            }

            Count++;
        }
    }

    return NULL;
}

static VOID WaitForAnyKey(EFI_SYSTEM_TABLE *SystemTable)
{
    EFI_INPUT_KEY Key;
    UINTN EventIndex;

    gBS->WaitForEvent(
        1,
        &SystemTable->ConIn->WaitForKey,
        &EventIndex
    );

    SystemTable->ConIn->ReadKeyStroke(
        SystemTable->ConIn,
        &Key
    );
}

static EFI_STATUS LaunchApplication(
    EFI_HANDLE ParentImageHandle,
    DCF5_FILE_INFO *Application
)
{
    EFI_STATUS Status;
    EFI_HANDLE ApplicationHandle = NULL;
    CHAR16 *ExitData = NULL;
    UINTN ExitDataSize = 0;

    if (Application == NULL || Application->Data == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    if (Application->OriginalSize == 0 ||
        Application->OriginalSize > (UINT64)(~(UINTN)0)) {
        return EFI_BAD_BUFFER_SIZE;
    }

    Print(L"\nLoading: %a\n", Application->Name);

    Status = gBS->LoadImage(
        FALSE,
        ParentImageHandle,
        NULL,
        Application->Data,
        (UINTN)Application->OriginalSize,
        &ApplicationHandle
    );

    if (EFI_ERROR(Status)) {
        Print(L"\n[ERROR] LoadImage failed: %r\n", Status);
        return Status;
    }

    Print(L"[PASS] Application loaded!\n");
    Print(L"Starting application...\n\n");

    Status = gBS->StartImage(
        ApplicationHandle,
        &ExitDataSize,
        &ExitData
    );

    if (ExitData != NULL) {
        Print(L"\nApplication exit information:\n%ls\n", ExitData);
        gBS->FreePool(ExitData);
    }

    gBS->UnloadImage(ApplicationHandle);

    if (EFI_ERROR(Status)) {
        Print(L"\n[ERROR] Application returned: %r\n", Status);
    } else {
        Print(L"\n[PASS] Application finished!\n");
    }

    return Status;
}

static EFI_STATUS RunApplicationMenu(
    EFI_HANDLE ImageHandle,
    EFI_SYSTEM_TABLE *SystemTable,
    DCF5_FILE_INFO *Files,
    UINT32 FileCount
)
{
    EFI_STATUS Status;
    EFI_INPUT_KEY Key;
    UINTN EventIndex;
    UINT32 ApplicationCount;
    UINT32 Selected = 0;

    ApplicationCount = CountApplications(Files, FileCount);

    while (TRUE) {
        SystemTable->ConOut->ClearScreen(SystemTable->ConOut);

        Print(L"\n");
        Print(L"========================================\n");
        Print(L"             MYOS APPLICATIONS\n");
        Print(L"========================================\n\n");

        Print(L"Applications found: %u\n\n", ApplicationCount);

        if (ApplicationCount == 0) {
            Print(L"No UEFI applications are available.\n\n");
            Print(L"Press ESC to return to the bootloader.\n");
        } else {
            UINT32 DisplayNumber = 0;

            for (UINT32 i = 0; i < FileCount; i++) {
                if (!IsEfiApplication(Files[i].Name) ||
                    IsKernelApplication(Files[i].Name)) {
                    continue;
                }

                if (DisplayNumber == Selected) {
                    Print(L" > [%u] %a\n", DisplayNumber + 1, Files[i].Name);
                } else {
                    Print(L"   [%u] %a\n", DisplayNumber + 1, Files[i].Name);
                }

                Print(L"       Size: %lu bytes\n\n", Files[i].OriginalSize);

                DisplayNumber++;
            }

            Print(L"----------------------------------------\n");
            Print(L" UP/DOWN : Select application\n");
            Print(L" ENTER   : Launch application\n");
            Print(L" ESC     : Return to bootloader\n");
            Print(L"----------------------------------------\n");
        }

        Status = gBS->WaitForEvent(
            1,
            &SystemTable->ConIn->WaitForKey,
            &EventIndex
        );

        if (EFI_ERROR(Status)) {
            return Status;
        }

        Status = SystemTable->ConIn->ReadKeyStroke(
            SystemTable->ConIn,
            &Key
        );

        if (EFI_ERROR(Status)) {
            continue;
        }

        /* ESC */
        if (Key.ScanCode == 0x0017) {
            return EFI_SUCCESS;
        }

        if (ApplicationCount == 0) {
            continue;
        }

        /* UP */
        if (Key.ScanCode == 0x0001) {
            if (Selected > 0) {
                Selected--;
            }
            continue;
        }

        /* DOWN */
        if (Key.ScanCode == 0x0002) {
            if (Selected + 1 < ApplicationCount) {
                Selected++;
            }
            continue;
        }

        /* ENTER */
        if (Key.UnicodeChar == L'\r') {
            DCF5_FILE_INFO *Application;

            Application = GetApplication(
                Files,
                FileCount,
                Selected
            );

            if (Application != NULL) {
                SystemTable->ConOut->ClearScreen(SystemTable->ConOut);

                Print(L"\n========================================\n");
                Print(L"          MYOS APPLICATION\n");
                Print(L"========================================\n");

                LaunchApplication(ImageHandle, Application);

                Print(L"\nPress any key to return to MyOS...\n");
                WaitForAnyKey(SystemTable);
            }
        }
    }
}

/* =====================================
   MAIN UEFI APPLICATION
   ===================================== */

EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_STATUS Status;
    EFI_PHYSICAL_ADDRESS HeapAddress = 0;
    UINTN HeapSize = HEAP_PAGE_COUNT * PAGE_SIZE;

    UINT8 *First, *Second, *Third;

    BOOLEAN Passed = TRUE;
    BOOLEAN DcaPassed;
    BOOLEAN HeapAllocated = FALSE;
    BOOLEAN MenuRan = FALSE;

    DCF5_FILE_INFO *ExtractedFiles = NULL;
    UINT32 ExtractedFileCount = 0;

    SystemTable->ConOut->ClearScreen(SystemTable->ConOut);
    SystemTable->ConOut->SetAttribute(
        SystemTable->ConOut,
        EFI_WHITE | EFI_BACKGROUND_BLUE
    );

    Print(L"\n========================================\n");
    Print(L"             MyOS MEMORY\n");
    Print(L"========================================\n\n");

    Print(L"Heap size: %u bytes\nAllocating heap pages...\n", HeapSize);

    Status = gBS->AllocatePages(
        AllocateAnyPages,
        EfiLoaderData,
        HEAP_PAGE_COUNT,
        &HeapAddress
    );

    if (EFI_ERROR(Status)) {
        Print(L"ERROR: Could not allocate heap!\nStatus: %r\n", Status);
        goto Finish;
    }

    HeapAllocated = TRUE;

    Print(L"Heap memory allocated!\nAddress: %p\n\n",
          (VOID *)(UINTN)HeapAddress);

    HeapInitialize((VOID *)(UINTN)HeapAddress, HeapSize);

    Print(L"Initial heap:\n");
    HeapPrint();

    Print(L"\nAllocating 100 bytes...\n");
    First = HeapAllocate(100);

    Print(L"Allocating 500 bytes...\n");
    Second = HeapAllocate(500);

    if (First == NULL || Second == NULL) {
        Print(L"ERROR: Heap allocation failed!\n");
        goto ReleaseHeap;
    }

    Print(L"First block: %p\nSecond block: %p\n\n", First, Second);

    Print(L"Testing memory writes and reads...\n");

    for (UINTN i = 0; i < 100; i++) {
        First[i] = (UINT8)i;
    }

    for (UINTN i = 0; i < 500; i++) {
        Second[i] = (UINT8)(i ^ 0x5A);
    }

    for (UINTN i = 0; i < 100; i++) {
        if (First[i] != (UINT8)i) {
            Passed = FALSE;
            break;
        }
    }

    for (UINTN i = 0; i < 500; i++) {
        if (Second[i] != (UINT8)(i ^ 0x5A)) {
            Passed = FALSE;
            break;
        }
    }

    Print(L"Heap memory test: %s\n", Passed ? L"PASSED!" : L"FAILED!");

    Print(L"\nHeap after allocations:\n");
    HeapPrint();

    Print(L"\nFreeing first block...\n");
    HeapFree(First);

    Print(L"Freeing second block...\n");
    HeapFree(Second);

    Print(L"\nHeap after freeing:\n");
    HeapPrint();

    Print(L"\nTesting reuse of freed memory...\n");

    Third = HeapAllocate(256);

    if (Third != NULL) {
        Print(L"Memory reused successfully!\n");
        HeapFree(Third);
    } else {
        Print(L"ERROR: Could not reuse heap memory!\n");
    }

    Print(L"\n========================================\n");
    Print(L"              DCA-1 TESTS\n");
    Print(L"========================================\n\n");

    DcaPassed = RunDcaTests();

    Print(L"\nDCA-1 overall result: %s\n",
          DcaPassed ? L"PASSED!" : L"FAILED!");

    Print(L"\nReading DCF5 archive...\n");

    Status = ReadDcf5Header(
        ImageHandle,
        &ExtractedFiles,
        &ExtractedFileCount
    );

    if (EFI_ERROR(Status)) {
        Print(L"\n[FAIL] DCF5 reader returned: %r\n", Status);
    } else {
        Print(L"\n[PASS] Extracted files are available in memory!\n");

        Print(L"\nStarting MyOS application manager...\n");

        RunApplicationMenu(
            ImageHandle,
            SystemTable,
            ExtractedFiles,
            ExtractedFileCount
        );

        MenuRan = TRUE;
    }

ReleaseHeap:

    if (HeapAllocated) {
        Print(L"\nReleasing heap pages...\n");

        HeapStart = NULL;

        Status = gBS->FreePages(HeapAddress, HEAP_PAGE_COUNT);

        if (EFI_ERROR(Status)) {
            Print(L"ERROR: Could not release heap pages! Status: %r\n", Status);
        } else {
            Print(L"Heap pages released successfully!\n");
        }
    }

Finish:

    Print(L"\nMyOS initialization finished!\n");

    if (!MenuRan) {
        Print(L"\nPress any key to return to bootloader.\n");
        WaitForAnyKey(SystemTable);
    }

    FreeExtractedFiles(ExtractedFiles, ExtractedFileCount);

    return EFI_SUCCESS;
}
'''

source = source[:source.index(marker)] + replacement

KERNEL.write_text(source, encoding="utf-8")

print("MYOS KERNEL UPDATED!")
print("Existing DCF5 extraction code preserved.")
print("Interactive UEFI application menu added.")
print("Updated file:", KERNEL)
