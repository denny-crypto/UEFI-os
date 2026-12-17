
#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

/* =========================================
   MEMORY MANAGER
   ========================================= */

#define HEAP_PAGE_COUNT 16
#define PAGE_SIZE 4096
#define ALIGNMENT 16

#define ALIGN_UP(value) \
    (((value) + ALIGNMENT - 1) & ~(ALIGNMENT - 1))

typedef struct HEAP_BLOCK {
    UINTN Size;
    BOOLEAN Free;
    struct HEAP_BLOCK *Next;
} HEAP_BLOCK;

#define HEADER_SIZE ALIGN_UP(sizeof(HEAP_BLOCK))

static HEAP_BLOCK *HeapStart = NULL;

static UINTN HeapAlign(UINTN Size)
{
    return ALIGN_UP(Size);
}

static VOID HeapInitialize(VOID *Memory, UINTN Size)
{
    HeapStart = (HEAP_BLOCK *)Memory;
    HeapStart->Size = Size - HEADER_SIZE;
    HeapStart->Free = TRUE;
    HeapStart->Next = NULL;
}

static VOID *HeapAllocate(UINTN Size)
{
    HEAP_BLOCK *Block;

    if (HeapStart == NULL || Size == 0)
        return NULL;

    Size = HeapAlign(Size);
    Block = HeapStart;

    while (Block != NULL) {
        if (Block->Free && Block->Size >= Size) {
            if (Block->Size >= Size + HEADER_SIZE + ALIGNMENT) {
                HEAP_BLOCK *NewBlock;

                NewBlock = (HEAP_BLOCK *)
                    ((UINT8 *)Block + HEADER_SIZE + Size);

                NewBlock->Size =
                    Block->Size - Size - HEADER_SIZE;

                NewBlock->Free = TRUE;
                NewBlock->Next = Block->Next;

                Block->Next = NewBlock;
                Block->Size = Size;
            }

            Block->Free = FALSE;
            return (UINT8 *)Block + HEADER_SIZE;
        }

        Block = Block->Next;
    }

    return NULL;
}

static VOID HeapFree(VOID *Memory)
{
    if (Memory == NULL)
        return;

    HEAP_BLOCK *Block = (HEAP_BLOCK *)
        ((UINT8 *)Memory - HEADER_SIZE);

    Block->Free = TRUE;
    Block = HeapStart;

    while (Block != NULL && Block->Next != NULL) {
        if (Block->Free && Block->Next->Free) {
            Block->Size += HEADER_SIZE + Block->Next->Size;
            Block->Next = Block->Next->Next;
        } else {
            Block = Block->Next;
        }
    }
}

static VOID HeapPrint(VOID)
{
    HEAP_BLOCK *Block = HeapStart;
    UINTN Number = 0;

    while (Block != NULL) {
        Print(L"Block %u: %u bytes - %s\n",
            Number,
            Block->Size,
            Block->Free ? L"FREE" : L"USED");

        Number++;
        Block = Block->Next;
    }
}

/* =========================================
   DCA-1 DECOMPRESSOR
   ========================================= */

#define DCA_OK             0
#define DCA_INVALID        1
#define DCA_OUTPUT_SMALL  2

static UINTN DcaDecompress(
    CONST UINT8 *Input,
    UINTN InputSize,
    UINT8 *Output,
    UINTN OutputCapacity,
    UINTN *OutputSize
)
{
    UINTN InPos = 0;
    UINTN OutPos = 0;

    if (Input == NULL || Output == NULL || OutputSize == NULL)
        return DCA_INVALID;

    *OutputSize = 0;

    while (InPos < InputSize) {
        UINT8 Control = Input[InPos++];
        UINT8 Type = Control >> 6;
        UINTN Length;
        UINTN Distance;

        if (Type == 0) {
            Length = (Control & 0x3F) + 1;

            if (Length > InputSize - InPos)
                return DCA_INVALID;

            if (Length > OutputCapacity - OutPos)
                return DCA_OUTPUT_SMALL;

            for (UINTN i = 0; i < Length; i++)
                Output[OutPos++] = Input[InPos++];
        }
        else if (Type == 1) {
            Length = (Control & 0x3F) + 3;

            if (InPos >= InputSize)
                return DCA_INVALID;

            if (Length > OutputCapacity - OutPos)
                return DCA_OUTPUT_SMALL;

            UINT8 Value = Input[InPos++];

            for (UINTN i = 0; i < Length; i++)
                Output[OutPos++] = Value;
        }
        else if (Type == 2) {
            Length = (Control & 0x3F) + 3;

            if (InPos >= InputSize)
                return DCA_INVALID;

            Distance = Input[InPos++];

            if (Distance == 0 || Distance > OutPos)
                return DCA_INVALID;

            if (Length > OutputCapacity - OutPos)
                return DCA_OUTPUT_SMALL;

            for (UINTN i = 0; i < Length; i++) {
                Output[OutPos] = Output[OutPos - Distance];
                OutPos++;
            }
        }
        else {
            return DCA_INVALID;
        }
    }

    *OutputSize = OutPos;
    return DCA_OK;
}

/* =========================================
   DCA-1 TESTS
   ========================================= */

static BOOLEAN TestDca(
    CONST CHAR16 *Name,
    CONST UINT8 *Compressed,
    UINTN CompressedSize,
    CONST UINT8 *Expected,
    UINTN ExpectedSize
)
{
    UINT8 Output[256];
    UINTN OutputSize = 0;

    UINTN Result = DcaDecompress(
        Compressed,
        CompressedSize,
        Output,
        sizeof(Output),
        &OutputSize
    );

    if (Result != DCA_OK || OutputSize != ExpectedSize) {
        Print(L"[FAIL] %s\n", Name);
        return FALSE;
    }

    for (UINTN i = 0; i < ExpectedSize; i++) {
        if (Output[i] != Expected[i]) {
            Print(L"[FAIL] %s\n", Name);
            return FALSE;
        }
    }

    Print(L"[PASS] %s\n", Name);
    return TRUE;
}

static BOOLEAN RunDcaTests(VOID)
{
    BOOLEAN Passed = TRUE;

    CONST UINT8 RawCompressed[] = {
        0x02, 'A', 'B', 'C'
    };

    CONST UINT8 RawExpected[] = {
        'A', 'B', 'C'
    };

    CONST UINT8 RepeatCompressed[] = {
        0x42, 'A'
    };

    CONST UINT8 RepeatExpected[] = {
        'A', 'A', 'A', 'A', 'A'
    };

    CONST UINT8 BackrefCompressed[] = {
        0x02, 'A', 'B', 'C',
        0x80, 3
    };

    CONST UINT8 BackrefExpected[] = {
        'A', 'B', 'C', 'A', 'B', 'C'
    };

    CONST UINT8 OverlapCompressed[] = {
        0x00, 'A',
        0x83, 1
    };

    CONST UINT8 OverlapExpected[] = {
        'A', 'A', 'A', 'A', 'A', 'A', 'A'
    };

    Passed &= TestDca(
        L"Raw packet",
        RawCompressed, sizeof(RawCompressed),
        RawExpected, sizeof(RawExpected));

    Passed &= TestDca(
        L"Repeat packet",
        RepeatCompressed, sizeof(RepeatCompressed),
        RepeatExpected, sizeof(RepeatExpected));

    Passed &= TestDca(
        L"Back-reference packet",
        BackrefCompressed, sizeof(BackrefCompressed),
        BackrefExpected, sizeof(BackrefExpected));

    Passed &= TestDca(
        L"Overlapping back-reference",
        OverlapCompressed, sizeof(OverlapCompressed),
        OverlapExpected, sizeof(OverlapExpected));

    {
        CONST UINT8 InvalidCompressed[] = {
            0x80, 1
        };

        UINT8 Output[16];
        UINTN OutputSize = 0;

        UINTN Result = DcaDecompress(
            InvalidCompressed,
            sizeof(InvalidCompressed),
            Output,
            sizeof(Output),
            &OutputSize
        );

        if (Result == DCA_INVALID)
            Print(L"[PASS] Invalid data rejection\n");
        else {
            Print(L"[FAIL] Invalid data rejection\n");
            Passed = FALSE;
        }
    }

    {
        CONST UINT8 LargeCompressed[] = {
            0x42, 'X'
        };

        UINT8 Output[2];
        UINTN OutputSize = 0;

        UINTN Result = DcaDecompress(
            LargeCompressed,
            sizeof(LargeCompressed),
            Output,
            sizeof(Output),
            &OutputSize
        );

        if (Result == DCA_OUTPUT_SMALL)
            Print(L"[PASS] Output size protection\n");
        else {
            Print(L"[FAIL] Output size protection\n");
            Passed = FALSE;
        }
    }

    return Passed;
}

/* =========================================
   DCF5 HEADER READER
   ========================================= */

#define DCF5_HEADER_SIZE 36

static UINT16 Read16(CONST UINT8 *Data)
{
    return (UINT16)Data[0] |
           ((UINT16)Data[1] << 8);
}

static UINT32 Read32(CONST UINT8 *Data)
{
    return (UINT32)Data[0] |
           ((UINT32)Data[1] << 8) |
           ((UINT32)Data[2] << 16) |
           ((UINT32)Data[3] << 24);
}

static UINT64 Read64(CONST UINT8 *Data)
{
    return (UINT64)Read32(Data) |
           ((UINT64)Read32(Data + 4) << 32);
}

static VOID ReadDcf5Header(EFI_HANDLE ImageHandle)
{
    EFI_STATUS Status;

    EFI_LOADED_IMAGE_PROTOCOL *LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;

    EFI_FILE_PROTOCOL *Root = NULL;
    EFI_FILE_PROTOCOL *Archive = NULL;

    UINT8 Header[DCF5_HEADER_SIZE];
    UINTN ReadSize = sizeof(Header);

    Print(L"\n========================================\n");
    Print(L"           DCF5 ARCHIVE READER          \n");
    Print(L"========================================\n\n");

    Print(L"Locating MyOS boot device...\n");

    Status = gBS->HandleProtocol(
        ImageHandle,
        &gEfiLoadedImageProtocolGuid,
        (VOID **)&LoadedImage
    );

    if (EFI_ERROR(Status) || LoadedImage == NULL) {
        Print(L"[FAIL] Cannot locate loaded image\n");
        return;
    }

    Status = gBS->HandleProtocol(
        LoadedImage->DeviceHandle,
        &gEfiSimpleFileSystemProtocolGuid,
        (VOID **)&FileSystem
    );

    if (EFI_ERROR(Status) || FileSystem == NULL) {
        Print(L"[FAIL] Cannot access boot filesystem\n");
        return;
    }

    Print(L"[PASS] Boot filesystem located\n");

    Status = FileSystem->OpenVolume(
        FileSystem,
        &Root
    );

    if (EFI_ERROR(Status)) {
        Print(L"[FAIL] Cannot open boot volume: %r\n", Status);
        return;
    }

    Print(L"Opening \\EFI\\BOOT\\MyOS.dcf...\n");

    Status = Root->Open(
        Root,
        &Archive,
        L"\\EFI\\BOOT\\MyOS.dcf",
        EFI_FILE_MODE_READ,
        0
    );

    if (EFI_ERROR(Status)) {
        Print(L"[FAIL] Cannot open MyOS.dcf: %r\n", Status);
        Root->Close(Root);
        return;
    }

    Print(L"[PASS] MyOS.dcf opened\n");
    Print(L"Reading DCF5 header...\n");

    Status = Archive->Read(
        Archive,
        &ReadSize,
        Header
    );

    if (EFI_ERROR(Status) || ReadSize != DCF5_HEADER_SIZE) {
        Print(L"[FAIL] Could not read complete header\n");
        goto CloseFiles;
    }

    if (Header[0] != 'D' ||
        Header[1] != 'C' ||
        Header[2] != 'F' ||
        Header[3] != '5') {

        Print(L"[FAIL] Invalid DCF5 magic\n");
        goto CloseFiles;
    }

    UINT16 Major = Read16(Header + 4);
    UINT16 Minor = Read16(Header + 6);
    UINT32 EntryCount = Read32(Header + 8);

    UINT64 DirectorySize = Read64(Header + 12);
    UINT64 DataSize = Read64(Header + 20);
    UINT64 Created = Read64(Header + 28);

    if (Major != 1 || Minor != 0) {
        Print(L"[FAIL] Unsupported DCF5 version\n");
        Print(L"Found version: %u.%u\n", Major, Minor);
        goto CloseFiles;
    }

    Print(L"\n[PASS] DCF5 magic verified\n");
    Print(L"[PASS] DCF5 version supported\n\n");

    Print(L"DCF5 ARCHIVE INFORMATION\n");
    Print(L"------------------------\n");
    Print(L"Version: %u.%u\n", Major, Minor);
    Print(L"Entries: %u\n", EntryCount);
    Print(L"Directory size: %Lu bytes\n", DirectorySize);
    Print(L"Data size: %Lu bytes\n", DataSize);
    Print(L"Created timestamp: %Lu\n", Created);

    Print(L"\n[PASS] DCF5 header read successfully!\n");

CloseFiles:

    if (Archive != NULL)
        Archive->Close(Archive);

    if (Root != NULL)
        Root->Close(Root);
}

/* =========================================
   MAIN
   ========================================= */

EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_STATUS Status;
    EFI_PHYSICAL_ADDRESS HeapAddress = 0;
    UINTN HeapSize = HEAP_PAGE_COUNT * PAGE_SIZE;

    UINT8 *First;
    UINT8 *Second;
    UINT8 *Third;

    SystemTable->ConOut->ClearScreen(SystemTable->ConOut);

    SystemTable->ConOut->SetAttribute(
        SystemTable->ConOut,
        EFI_WHITE | EFI_BACKGROUND_BLUE
    );

    Print(L"\n========================================\n");
    Print(L"               MyOS MEMORY              \n");
    Print(L"========================================\n\n");

    Print(L"Heap size: %u bytes\n", HeapSize);
    Print(L"Allocating heap pages...\n");

    Status = gBS->AllocatePages(
        AllocateAnyPages,
        EfiLoaderData,
        HEAP_PAGE_COUNT,
        &HeapAddress
    );

    if (EFI_ERROR(Status)) {
        Print(L"ERROR: Could not allocate heap!\n");
        Print(L"Status: %r\n", Status);
        goto Finish;
    }

    Print(L"Heap memory allocated!\n");
    Print(L"Address: %p\n\n", (VOID *)(UINTN)HeapAddress);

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

    Print(L"First block: %p\n", First);
    Print(L"Second block: %p\n\n", Second);

    Print(L"Testing memory writes and reads...\n");

    for (UINTN i = 0; i < 100; i++)
        First[i] = (UINT8)i;

    for (UINTN i = 0; i < 500; i++)
        Second[i] = (UINT8)(i ^ 0x5A);

    BOOLEAN HeapPassed = TRUE;

    for (UINTN i = 0; i < 100; i++) {
        if (First[i] != (UINT8)i) {
            HeapPassed = FALSE;
            break;
        }
    }

    for (UINTN i = 0; i < 500; i++) {
        if (Second[i] != (UINT8)(i ^ 0x5A)) {
            HeapPassed = FALSE;
            break;
        }
    }

    Print(L"Heap memory test: %s\n",
        HeapPassed ? L"PASSED!" : L"FAILED!");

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
    Print(L"              DCA-1 TESTS               \n");
    Print(L"========================================\n\n");

    BOOLEAN DcaPassed = RunDcaTests();

    Print(L"\nDCA-1 overall result: %s\n",
        DcaPassed ? L"PASSED!" : L"FAILED!");

    ReadDcf5Header(ImageHandle);

ReleaseHeap:

    Print(L"\nReleasing heap pages...\n");
    HeapStart = NULL;

    Status = gBS->FreePages(HeapAddress, HEAP_PAGE_COUNT);

    if (EFI_ERROR(Status)) {
        Print(L"ERROR: Could not release heap pages!\n");
        Print(L"Status: %r\n", Status);
    } else {
        Print(L"Heap pages released successfully!\n");
    }

Finish:

    Print(L"\nMyOS tests finished!\n");
    Print(L"\nPress any key to return to bootloader.\n");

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

    return EFI_SUCCESS;
}
