#include <Library/BaseLib.h>
#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Library/BaseMemoryLib.h>

/* =====================================
   MEMORY MANAGER
   ===================================== */

#define HEAP_PAGE_COUNT 16
#define PAGE_SIZE 4096
#define ALIGNMENT 16
#define ALIGN_UP(value) (((value) + ALIGNMENT - 1) & ~(ALIGNMENT - 1))

typedef struct HEAP_BLOCK {
    UINTN Size;
    BOOLEAN Free;
    struct HEAP_BLOCK *Next;
} HEAP_BLOCK;

#define HEAP_HEADER_SIZE ALIGN_UP(sizeof(HEAP_BLOCK))
static HEAP_BLOCK *HeapStart = NULL;

static UINTN HeapAlign(UINTN Size) { return ALIGN_UP(Size); }

static VOID HeapInitialize(VOID *Memory, UINTN Size)
{
    HeapStart = (HEAP_BLOCK *)Memory;
    HeapStart->Size = Size - HEAP_HEADER_SIZE;
    HeapStart->Free = TRUE;
    HeapStart->Next = NULL;
}

static VOID *HeapAllocate(UINTN Size)
{
    HEAP_BLOCK *Block;
    if (HeapStart == NULL || Size == 0) return NULL;
    Size = HeapAlign(Size);
    Block = HeapStart;
    while (Block != NULL) {
        if (Block->Free && Block->Size >= Size) {
            if (Block->Size >= Size + HEAP_HEADER_SIZE + ALIGNMENT) {
                HEAP_BLOCK *NewBlock = (HEAP_BLOCK *)((UINT8 *)Block + HEAP_HEADER_SIZE + Size);
                NewBlock->Size = Block->Size - Size - HEAP_HEADER_SIZE;
                NewBlock->Free = TRUE;
                NewBlock->Next = Block->Next;
                Block->Next = NewBlock;
                Block->Size = Size;
            }
            Block->Free = FALSE;
            return (UINT8 *)Block + HEAP_HEADER_SIZE;
        }
        Block = Block->Next;
    }
    return NULL;
}

static VOID HeapFree(VOID *Memory)
{
    HEAP_BLOCK *Block;
    if (Memory == NULL) return;
    Block = (HEAP_BLOCK *)((UINT8 *)Memory - HEAP_HEADER_SIZE);
    Block->Free = TRUE;
    Block = HeapStart;
    while (Block != NULL && Block->Next != NULL) {
        if (Block->Free && Block->Next->Free) {
            Block->Size += HEAP_HEADER_SIZE + Block->Next->Size;
            Block->Next = Block->Next->Next;
        } else Block = Block->Next;
    }
}

static VOID HeapPrint(VOID)
{
    HEAP_BLOCK *Block = HeapStart;
    UINTN Number = 0;
    while (Block != NULL) {
        Print(L"Block %u: %u bytes - %s\n", Number, Block->Size,
              Block->Free ? L"FREE" : L"USED");
        Number++;
        Block = Block->Next;
    }
}

/* =====================================
   DCA-1 DECOMPRESSOR AND TESTS
   ===================================== */

#define DCA_OK 0
#define DCA_INVALID 1
#define DCA_OUTPUT_SMALL 2

static UINTN DcaDecompress(CONST UINT8 *Input, UINTN InputSize,
                           UINT8 *Output, UINTN OutputCapacity,
                           UINTN *OutputSize)
{
    UINTN InPos = 0, OutPos = 0;
    if (Input == NULL || Output == NULL || OutputSize == NULL) return DCA_INVALID;
    *OutputSize = 0;
    while (InPos < InputSize) {
        UINT8 Control = Input[InPos++];
        UINT8 Type = Control >> 6;
        UINTN Length, Distance;
        if (Type == 0) {
            Length = (Control & 0x3F) + 1;
            if (Length > InputSize - InPos) return DCA_INVALID;
            if (OutPos > OutputCapacity || Length > OutputCapacity - OutPos) return DCA_OUTPUT_SMALL;
            for (UINTN i = 0; i < Length; i++) Output[OutPos++] = Input[InPos++];
        } else if (Type == 1) {
            UINT8 Value;
            Length = (Control & 0x3F) + 3;
            if (InPos >= InputSize) return DCA_INVALID;
            if (OutPos > OutputCapacity || Length > OutputCapacity - OutPos) return DCA_OUTPUT_SMALL;
            Value = Input[InPos++];
            for (UINTN i = 0; i < Length; i++) Output[OutPos++] = Value;
        } else if (Type == 2) {
            Length = (Control & 0x3F) + 3;
            if (InPos >= InputSize) return DCA_INVALID;
            Distance = Input[InPos++];
            if (Distance == 0 || Distance > OutPos) return DCA_INVALID;
            if (OutPos > OutputCapacity || Length > OutputCapacity - OutPos) return DCA_OUTPUT_SMALL;
            for (UINTN i = 0; i < Length; i++) {
                Output[OutPos] = Output[OutPos - Distance];
                OutPos++;
            }
        } else return DCA_INVALID;
    }
    *OutputSize = OutPos;
    return DCA_OK;
}

static BOOLEAN TestDca(CONST CHAR16 *Name, CONST UINT8 *Compressed,
                       UINTN CompressedSize, CONST UINT8 *Expected,
                       UINTN ExpectedSize)
{
    UINT8 Output[256];
    UINTN OutputSize = 0;
    UINTN Result = DcaDecompress(Compressed, CompressedSize, Output, sizeof(Output), &OutputSize);
    if (Result != DCA_OK || OutputSize != ExpectedSize) {
        Print(L"[FAIL] %s\n", Name);
        return FALSE;
    }
    for (UINTN i = 0; i < ExpectedSize; i++) {
        if (Output[i] != Expected[i]) { Print(L"[FAIL] %s\n", Name); return FALSE; }
    }
    Print(L"[PASS] %s\n", Name);
    return TRUE;
}

static BOOLEAN RunDcaTests(VOID)
{
    BOOLEAN Passed = TRUE;
    CONST UINT8 RawCompressed[] = { 0x02, 'A', 'B', 'C' };
    CONST UINT8 RawExpected[] = { 'A', 'B', 'C' };
    CONST UINT8 RepeatCompressed[] = { 0x42, 'A' };
    CONST UINT8 RepeatExpected[] = { 'A', 'A', 'A', 'A', 'A' };
    CONST UINT8 BackrefCompressed[] = { 0x02, 'A', 'B', 'C', 0x80, 3 };
    CONST UINT8 BackrefExpected[] = { 'A', 'B', 'C', 'A', 'B', 'C' };
    CONST UINT8 OverlapCompressed[] = { 0x00, 'A', 0x83, 1 };
    CONST UINT8 OverlapExpected[] = { 'A', 'A', 'A', 'A', 'A', 'A', 'A' };
    Passed &= TestDca(L"Raw packet", RawCompressed, sizeof(RawCompressed), RawExpected, sizeof(RawExpected));
    Passed &= TestDca(L"Repeat packet", RepeatCompressed, sizeof(RepeatCompressed), RepeatExpected, sizeof(RepeatExpected));
    Passed &= TestDca(L"Back-reference packet", BackrefCompressed, sizeof(BackrefCompressed), BackrefExpected, sizeof(BackrefExpected));
    Passed &= TestDca(L"Overlapping back-reference", OverlapCompressed, sizeof(OverlapCompressed), OverlapExpected, sizeof(OverlapExpected));
    {
        CONST UINT8 Bad[] = { 0x80, 1 };
        UINT8 Out[16]; UINTN OutSize = 0;
        if (DcaDecompress(Bad, sizeof(Bad), Out, sizeof(Out), &OutSize) == DCA_INVALID)
            Print(L"[PASS] Invalid data rejection\n");
        else { Print(L"[FAIL] Invalid data rejection\n"); Passed = FALSE; }
    }
    {
        CONST UINT8 Large[] = { 0x42, 'X' };
        UINT8 Out[2]; UINTN OutSize = 0;
        if (DcaDecompress(Large, sizeof(Large), Out, sizeof(Out), &OutSize) == DCA_OUTPUT_SMALL)
            Print(L"[PASS] Output size protection\n");
        else { Print(L"[FAIL] Output size protection\n"); Passed = FALSE; }
    }
    return Passed;
}

/* =====================================
   DCF5 FORMAT AND FILE RECORDS
   ===================================== */

#define DCF5_HEADER_SIZE 36
#define DCF5_ENTRY_HEADER_SIZE 36
#define DCF5_CHUNK_HEADER_SIZE 9
#define DCF5_MAX_NAME_SIZE 255
#define DCF5_CHUNK_SIZE 1048576
#define DCF5_FILE 1
#define DCF5_DIRECTORY 2
#define DCF5_METHOD_STORED 0
#define DCF5_METHOD_DCA 1
#define DCF5_METHOD_CHUNKED 2

typedef struct {
    CHAR8 Name[DCF5_MAX_NAME_SIZE + 1];
    UINT64 OriginalSize;
    UINT64 PackedSize;
    UINT32 Checksum;
    UINT8 Method;
    UINT8 *Data;              /* Extracted file contents remain here until exit. */
} DCF5_FILE_INFO;

DCF5_FILE_INFO *FindFileByName(
    DCF5_FILE_INFO *Files,
    UINT32 FileCount,
    CONST CHAR8 *Name
)
{
    if (Files == NULL || Name == NULL) {
        return NULL;
    }

    for (UINT32 i = 0; i < FileCount; i++) {
        if (AsciiStrCmp(Files[i].Name, Name) == 0) {
            return &Files[i];
        }
    }

    return NULL;
}

VOID DisplayFileContents(DCF5_FILE_INFO *File)
{
    if (File == NULL) {
        Print(L"\n[ERROR] File not found!\n");
        return;
    }

    Print(L"\n========================================\n");
    Print(L"FILE: %a\n", File->Name);
    Print(L"SIZE: %lu bytes\n", File->OriginalSize);
    Print(L"========================================\n");

    if (File->OriginalSize > 0) {
        Print(
            L"%.*a\n",
            (INT32)File->OriginalSize,
            (CHAR8 *)File->Data
        );
    } else {
        Print(L"(Empty file)\n");
    }
}

/* =====================================
   UEFI APPLICATION DISCOVERY
   ===================================== */

static BOOLEAN IsEfiApplication(CONST CHAR8 *Name)
{
    UINTN Length;

    if (Name == NULL) {
        return FALSE;
    }

    Length = AsciiStrLen(Name);

    if (Length < 4) {
        return FALSE;
    }

    /* Check the final four characters, ignoring case. */
    CHAR8 A = Name[Length - 4];
    CHAR8 B = Name[Length - 3];
    CHAR8 C = Name[Length - 2];
    CHAR8 D = Name[Length - 1];

    if (A == '.') {
        if (B == 'e' || B == 'E') {
            if (C == 'f' || C == 'F') {
                if (D == 'i' || D == 'I') {
                    return TRUE;
                }
            }
        }
    }

    return FALSE;
}

static VOID DisplayApplications(
    DCF5_FILE_INFO *Files,
    UINT32 FileCount
)
{
    UINT32 ApplicationCount = 0;

    Print(L"\n");
    Print(L"========================================\n");
    Print(L"           MyOS APPLICATIONS\n");
    Print(L"========================================\n\n");

    for (UINT32 i = 0; i < FileCount; i++) {
        if (IsEfiApplication(Files[i].Name)) {
            ApplicationCount++;

            Print(
                L"[%u] %a\n",
                ApplicationCount,
                Files[i].Name
            );

            Print(
                L"    Size: %lu bytes\n\n",
                Files[i].OriginalSize
            );
        }
    }

    Print(L"----------------------------------------\n");
    Print(L"UEFI applications found: %u\n", ApplicationCount);
    Print(L"----------------------------------------\n");

    if (ApplicationCount == 0) {
        Print(L"\nNo .efi applications were found in MyOS.dcf.\n");
    }
}

static UINT16 Read16(CONST UINT8 *D)
{ return (UINT16)((UINT16)D[0] | ((UINT16)D[1] << 8)); }
static UINT32 Read32(CONST UINT8 *D)
{ return (UINT32)((UINT32)D[0] | ((UINT32)D[1] << 8) | ((UINT32)D[2] << 16) | ((UINT32)D[3] << 24)); }
static UINT64 Read64(CONST UINT8 *D)
{
    UINT32 Low =
        ((UINT32)D[0]) |
        ((UINT32)D[1] << 8) |
        ((UINT32)D[2] << 16) |
        ((UINT32)D[3] << 24);

    UINT32 High =
        ((UINT32)D[4]) |
        ((UINT32)D[5] << 8) |
        ((UINT32)D[6] << 16) |
        ((UINT32)D[7] << 24);

    return ((UINT64)High << 32) | Low;
}

static EFI_STATUS ReadExact(EFI_FILE_PROTOCOL *File, VOID *Buffer, UINTN Size)
{
    UINT8 *Bytes = (UINT8 *)Buffer;
    UINTN Total = 0;
    while (Total < Size) {
        UINTN Amount = Size - Total;
        EFI_STATUS Status = File->Read(File, &Amount, Bytes + Total);
        if (EFI_ERROR(Status)) return Status;
        if (Amount == 0) return EFI_END_OF_FILE;
        Total += Amount;
    }
    return EFI_SUCCESS;
}

static UINT32 Crc32Update(UINT32 Crc, CONST UINT8 *Data, UINTN Size)
{
    for (UINTN i = 0; i < Size; i++) {
        Crc ^= Data[i];
        for (UINTN Bit = 0; Bit < 8; Bit++)
            Crc = (Crc & 1) ? ((Crc >> 1) ^ 0xEDB88320) : (Crc >> 1);
    }
    return Crc;
}

static EFI_STATUS ReadDcf5Directory(EFI_FILE_PROTOCOL *Archive,
                                    UINT32 EntryCount, UINT64 DirectorySize,
                                    DCF5_FILE_INFO *Files, UINT32 *FileCount,
                                    UINT64 *TotalPackedSize)
{
    UINT64 Consumed = 0, PackedSum = 0;
    UINT8 Entry[DCF5_ENTRY_HEADER_SIZE];
    CHAR8 Name[DCF5_MAX_NAME_SIZE + 1];
    *FileCount = 0;
    *TotalPackedSize = 0;
    Print(L"\n========================================\n           DCF5 DIRECTORY\n========================================\n\n");
    if ((UINTN)EntryCount > (UINTN)DirectorySize / (DCF5_ENTRY_HEADER_SIZE + 1)) return EFI_COMPROMISED_DATA;
    for (UINT32 Index = 0; Index < EntryCount; Index++) {
        UINT8 Kind, Method;
        UINT16 NameSize;
        UINT64 OriginalSize, PackedSize;
        UINT32 Checksum;
        EFI_STATUS Status;
        if (Consumed > DirectorySize || DirectorySize - Consumed < DCF5_ENTRY_HEADER_SIZE) return EFI_COMPROMISED_DATA;
        Status = ReadExact(Archive, Entry, sizeof(Entry));
        if (EFI_ERROR(Status)) return Status;
        Consumed += DCF5_ENTRY_HEADER_SIZE;
        Kind = Entry[0]; Method = Entry[1]; NameSize = Read16(&Entry[2]);
        OriginalSize = Read64(&Entry[4]); PackedSize = Read64(&Entry[12]);
        Checksum = Read32(&Entry[20]);
        if (NameSize == 0 || NameSize > DCF5_MAX_NAME_SIZE) return EFI_COMPROMISED_DATA;
        if (Consumed > DirectorySize || (UINT64)NameSize > DirectorySize - Consumed) return EFI_COMPROMISED_DATA;
        if (Kind != DCF5_FILE && Kind != DCF5_DIRECTORY) return EFI_COMPROMISED_DATA;
        if (Kind == DCF5_FILE && Method != DCF5_METHOD_CHUNKED) return EFI_COMPROMISED_DATA;
        if (Kind == DCF5_DIRECTORY && (Method != DCF5_METHOD_STORED || OriginalSize != 0 || PackedSize != 0 || Checksum != 0)) return EFI_COMPROMISED_DATA;
        Status = ReadExact(Archive, Name, NameSize);
        if (EFI_ERROR(Status)) return Status;
        Consumed += NameSize;
        Name[NameSize] = '\0';
        Print(L"----------------------------------------\nEntry: %u\nName: %a\nType: %s\nMethod: %u\nOriginal: %lu bytes\nPacked: %lu bytes\nChecksum: 0x%08x\n\n",
              Index + 1, Name, Kind == DCF5_FILE ? L"FILE" : L"DIRECTORY",
              Method, OriginalSize, PackedSize, Checksum);
        if (Kind == DCF5_FILE) {
            UINT32 F = *FileCount;
            if (PackedSize > (~(UINT64)0) - PackedSum) return EFI_COMPROMISED_DATA;
            PackedSum += PackedSize;
            CopyMem(Files[F].Name, Name, (UINTN)NameSize + 1);
            Files[F].OriginalSize = OriginalSize;
            Files[F].PackedSize = PackedSize;
            Files[F].Checksum = Checksum;
            Files[F].Method = Method;
            Files[F].Data = NULL;
            (*FileCount)++;
        }
    }
    if (Consumed != DirectorySize) return EFI_COMPROMISED_DATA;
    *TotalPackedSize = PackedSum;
    Print(L"[PASS] All directory entries read successfully!\n[PASS] Directory size verified!\nFiles found: %u\nTotal packed file data: %lu bytes\n", *FileCount, PackedSum);
    return EFI_SUCCESS;
}

/* =====================================
   EXTRACT ALL FILES INTO MEMORY
   ===================================== */

static EFI_STATUS ReadDcf5AllFiles(EFI_FILE_PROTOCOL *Archive,
                                   DCF5_FILE_INFO *Files,
                                   UINT32 FileCount, UINT64 DataSize)
{
    EFI_STATUS Status = EFI_SUCCESS;
    UINT8 *Compressed = NULL, *ChunkOutput = NULL;
    UINT64 TotalPackedRead = 0, TotalOriginalRead = 0;
    Print(L"\n========================================\n          DCF5 EXTRACTION\n========================================\n");
    Status = gBS->AllocatePool(EfiLoaderData, DCF5_CHUNK_SIZE, (VOID **)&Compressed);
    if (EFI_ERROR(Status)) { Print(L"[FAIL] Could not allocate compressed buffer\n"); return Status; }
    Status = gBS->AllocatePool(EfiLoaderData, DCF5_CHUNK_SIZE, (VOID **)&ChunkOutput);
    if (EFI_ERROR(Status)) { Print(L"[FAIL] Could not allocate chunk output buffer\n"); gBS->FreePool(Compressed); return Status; }

    for (UINT32 FileIndex = 0; FileIndex < FileCount; FileIndex++) {
        DCF5_FILE_INFO *File = &Files[FileIndex];
        UINT64 PackedRemaining = File->PackedSize, FileOutput = 0;
        UINT32 Crc = 0xFFFFFFFF, ChunkCount = 0;
        UINTN AllocationSize;
        Print(L"\n----------------------------------------\nFILE %u OF %u\n----------------------------------------\nName: %a\nOriginal size: %lu bytes\nPacked size: %lu bytes\nExpected CRC32: 0x%08x\n",
              FileIndex + 1, FileCount, File->Name, File->OriginalSize, File->PackedSize, File->Checksum);
        if (File->Method != DCF5_METHOD_CHUNKED) { Status = EFI_UNSUPPORTED; goto Cleanup; }
        if (File->OriginalSize > (UINT64)(~(UINTN)0)) { Print(L"[FAIL] File is too large for this UEFI architecture\n"); Status = EFI_OUT_OF_RESOURCES; goto Cleanup; }
        AllocationSize = (File->OriginalSize == 0) ? 1 : (UINTN)File->OriginalSize;
        Status = gBS->AllocatePool(EfiLoaderData, AllocationSize, (VOID **)&File->Data);
        if (EFI_ERROR(Status)) { Print(L"[FAIL] Could not allocate memory for extracted file\n"); goto Cleanup; }

        while (PackedRemaining > 0) {
            UINT8 H[DCF5_CHUNK_HEADER_SIZE], ChunkMethod;
            UINT32 RawSize, CompressedSize;
            UINTN ActualOutputSize = 0;
            if (PackedRemaining < DCF5_CHUNK_HEADER_SIZE) { Status = EFI_COMPROMISED_DATA; goto Cleanup; }
            Status = ReadExact(Archive, H, sizeof(H));
            if (EFI_ERROR(Status)) goto Cleanup;
            PackedRemaining -= DCF5_CHUNK_HEADER_SIZE;
            TotalPackedRead += DCF5_CHUNK_HEADER_SIZE;
            ChunkMethod = H[0]; RawSize = Read32(&H[1]); CompressedSize = Read32(&H[5]);
            if (RawSize == 0 || RawSize > DCF5_CHUNK_SIZE || CompressedSize == 0 ||
                CompressedSize > DCF5_CHUNK_SIZE || CompressedSize > PackedRemaining) {
                Print(L"[FAIL] Invalid chunk sizes\n"); Status = EFI_COMPROMISED_DATA; goto Cleanup;
            }
            if (FileOutput > File->OriginalSize || RawSize > File->OriginalSize - FileOutput) {
                Print(L"[FAIL] Chunk exceeds original file size\n"); Status = EFI_COMPROMISED_DATA; goto Cleanup;
            }
            if (ChunkMethod == DCF5_METHOD_STORED) {
                if (CompressedSize != RawSize) { Status = EFI_COMPROMISED_DATA; goto Cleanup; }
                Status = ReadExact(Archive, ChunkOutput, RawSize);
                if (EFI_ERROR(Status)) goto Cleanup;
                ActualOutputSize = RawSize;
            } else if (ChunkMethod == DCF5_METHOD_DCA) {
                Status = ReadExact(Archive, Compressed, CompressedSize);
                if (EFI_ERROR(Status)) goto Cleanup;
                if (DcaDecompress(Compressed, CompressedSize, ChunkOutput, DCF5_CHUNK_SIZE, &ActualOutputSize) != DCA_OK || ActualOutputSize != RawSize) {
                    Print(L"[FAIL] DCA decompression failed\n"); Status = EFI_COMPROMISED_DATA; goto Cleanup;
                }
            } else { Print(L"[FAIL] Unknown chunk method\n"); Status = EFI_COMPROMISED_DATA; goto Cleanup; }
            if (ActualOutputSize != RawSize) { Status = EFI_COMPROMISED_DATA; goto Cleanup; }
            /* Copy decompressed chunk into the persistent per-file allocation. */
            CopyMem(File->Data + (UINTN)FileOutput, ChunkOutput, ActualOutputSize);
            Crc = Crc32Update(Crc, ChunkOutput, ActualOutputSize);
            FileOutput += ActualOutputSize;
            PackedRemaining -= CompressedSize;
            TotalPackedRead += CompressedSize;
            ChunkCount++;
        }
        {
            UINT32 FinalCrc = Crc ^ 0xFFFFFFFF;
            Print(L"Chunks read: %u\nDecompressed size: %lu bytes\nCalculated CRC32: 0x%08x\n", ChunkCount, FileOutput, FinalCrc);
            if (FileOutput != File->OriginalSize) { Print(L"[FAIL] Original file size mismatch\n"); Status = EFI_COMPROMISED_DATA; goto Cleanup; }
            Print(L"[PASS] Original file size verified!\n");
            if (FinalCrc != File->Checksum) { Print(L"[FAIL] CRC32 checksum mismatch\n"); Status = EFI_CRC_ERROR; goto Cleanup; }
            Print(L"[PASS] CRC32 checksum verified!\n[PASS] File extracted and verified in memory!\n");
        }
        if (FileOutput > (~(UINT64)0) - TotalOriginalRead) { Status = EFI_COMPROMISED_DATA; goto Cleanup; }
        TotalOriginalRead += FileOutput;
    }
    if (TotalPackedRead != DataSize) {
        Print(L"[FAIL] Archive data size mismatch\nExpected: %lu bytes\nRead: %lu bytes\n", DataSize, TotalPackedRead);
        Status = EFI_COMPROMISED_DATA; goto Cleanup;
    }
    Print(L"\n========================================\n         DCF5 EXTRACTION RESULTS\n========================================\nFiles extracted: %u\nPacked bytes read: %lu\nOriginal bytes in memory: %lu\n[PASS] All files extracted and verified!\n[PASS] Complete archive data size verified!\n",
          FileCount, TotalPackedRead, TotalOriginalRead);
    Print(L"\nEXTRACTED FILES IN MEMORY\n");
    for (UINT32 i = 0; i < FileCount; i++)
        Print(L"  %a - %lu bytes - address %p\n", Files[i].Name, Files[i].OriginalSize, Files[i].Data);
Cleanup:
    if (Compressed != NULL) gBS->FreePool(Compressed);
    if (ChunkOutput != NULL) gBS->FreePool(ChunkOutput);
    return Status;
}

static VOID FreeExtractedFiles(DCF5_FILE_INFO *Files, UINT32 FileCount)
{
    if (Files == NULL) return;
    for (UINT32 i = 0; i < FileCount; i++) {
        if (Files[i].Data != NULL) {
            gBS->FreePool(Files[i].Data);
            Files[i].Data = NULL;
        }
    }
    gBS->FreePool(Files);
}

/* =====================================
   DCF5 HEADER AND ARCHIVE READER
   ===================================== */

static EFI_STATUS ReadDcf5Header(EFI_HANDLE ImageHandle,
                                 DCF5_FILE_INFO **FilesOut,
                                 UINT32 *FileCountOut)
{
    EFI_STATUS Status;
    EFI_LOADED_IMAGE_PROTOCOL *LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;
    EFI_FILE_PROTOCOL *Root = NULL, *Archive = NULL;
    UINT8 Header[DCF5_HEADER_SIZE];
    UINT16 Major, Minor;
    UINT32 EntryCount, FileCount = 0;
    UINT64 DirectorySize, DataSize, Created, TotalPackedSize = 0;
    DCF5_FILE_INFO *Files = NULL;
    *FilesOut = NULL;
    *FileCountOut = 0;
    Print(L"\n========================================\n             DCF5 READER\n========================================\n");
    Status = gBS->HandleProtocol(ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&LoadedImage);
    if (EFI_ERROR(Status) || LoadedImage == NULL) return EFI_ERROR(Status) ? Status : EFI_NOT_FOUND;
    Status = gBS->HandleProtocol(LoadedImage->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&FileSystem);
    if (EFI_ERROR(Status) || FileSystem == NULL) return EFI_ERROR(Status) ? Status : EFI_NOT_FOUND;
    Print(L"[PASS] Boot filesystem located\n");
    Status = FileSystem->OpenVolume(FileSystem, &Root);
    if (EFI_ERROR(Status)) return Status;
    Status = Root->Open(Root, &Archive, L"\\EFI\\BOOT\\MyOS.dcf", EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(Status)) { Print(L"[FAIL] MyOS.dcf could not be opened\n"); Root->Close(Root); return Status; }
    Print(L"[PASS] MyOS.dcf opened\n");
    Status = ReadExact(Archive, Header, sizeof(Header));
    if (EFI_ERROR(Status)) goto CloseFiles;
    if (Header[0] != 'D' || Header[1] != 'C' || Header[2] != 'F' || Header[3] != '5') {
        Print(L"[FAIL] DCF5 magic is invalid\n"); Status = EFI_UNSUPPORTED; goto CloseFiles;
    }
    Print(L"[PASS] DCF5 magic verified\n");
    Major = Read16(&Header[4]); Minor = Read16(&Header[6]);
    if (Major != 1 || Minor != 0) { Print(L"[FAIL] Unsupported DCF5 version\n"); Status = EFI_UNSUPPORTED; goto CloseFiles; }
    EntryCount = Read32(&Header[8]); DirectorySize = Read64(&Header[12]);
    DataSize = Read64(&Header[20]); Created = Read64(&Header[28]);
    Print(L"\nDCF5 ARCHIVE INFORMATION\n------------------------\nVersion: %u.%u\nEntries: %u\nDirectory size: %lu bytes\nData size: %lu bytes\nCreated: %lu\n",
          Major, Minor, EntryCount, DirectorySize, DataSize, Created);
    if (EntryCount > 0) {
        if ((UINTN)EntryCount > (~(UINTN)0) / sizeof(DCF5_FILE_INFO)) { Status = EFI_OUT_OF_RESOURCES; goto CloseFiles; }
        Status = gBS->AllocatePool(EfiLoaderData, (UINTN)EntryCount * sizeof(DCF5_FILE_INFO), (VOID **)&Files);
        if (EFI_ERROR(Status)) goto CloseFiles;
        for (UINT32 i = 0; i < EntryCount; i++) Files[i].Data = NULL;
    }
    Status = ReadDcf5Directory(Archive, EntryCount, DirectorySize, Files, &FileCount, &TotalPackedSize);
    if (EFI_ERROR(Status)) goto CloseFiles;
    if (TotalPackedSize != DataSize) { Print(L"[FAIL] Directory packed sizes do not match DataSize\n"); Status = EFI_COMPROMISED_DATA; goto CloseFiles; }
    Print(L"\n[PASS] Directory packed size matches archive DataSize!\n");
Status = ReadDcf5AllFiles(Archive, Files, FileCount, DataSize);

if (EFI_ERROR(Status)) {
    goto CloseFiles;
}

*FilesOut = Files;
*FileCountOut = FileCount;
Files = NULL;
CloseFiles:
    if (Files != NULL) FreeExtractedFiles(Files, FileCount);
    if (Archive != NULL) Archive->Close(Archive);
    if (Root != NULL) Root->Close(Root);
    return Status;
}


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
