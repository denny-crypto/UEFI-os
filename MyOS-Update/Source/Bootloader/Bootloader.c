
#include <Uefi.h>

#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DevicePathLib.h>
#include <Library/BaseMemoryLib.h>

#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

/* =========================================
   DCF5 FORMAT
   ========================================= */
/* =========================================
   MULTI-ARCHITECTURE DCF SELECTION
   ========================================= */

#if defined(MDE_CPU_X64)

#define MYOS_DCF_PATH \
    L"\\EFI\\BOOT\\MyOS_X64.dcf"

#define MYOS_DCF_DEVICE_PATH \
    L"EFI\\BOOT\\MyOS_X64.dcf"

#elif defined(MDE_CPU_AARCH64)

#define MYOS_DCF_PATH \
    L"\\EFI\\BOOT\\MyOS_ARM64.dcf"

#define MYOS_DCF_DEVICE_PATH \
    L"EFI\\BOOT\\MyOS_ARM64.dcf"

#elif defined(MDE_CPU_IA32)

#define MYOS_DCF_PATH \
    L"\\EFI\\BOOT\\MyOS_IA32.dcf"

#define MYOS_DCF_DEVICE_PATH \
    L"EFI\\BOOT\\MyOS_IA32.dcf"

#else

#error Unsupported MyOS architecture

#endif
#define DCF5_HEADER_SIZE       36
#define DCF5_ENTRY_SIZE        36
#define DCF5_CHUNK_HEADER_SIZE 9
#define DCF5_MAX_NAME_SIZE     255
#define DCF5_CHUNK_SIZE        1048576

#define DCF5_FILE              1
#define DCF5_DIRECTORY         2

#define DCF5_METHOD_STORED     0
#define DCF5_METHOD_DCA        1
#define DCF5_METHOD_CHUNKED    2

#define MAX_KERNEL_SIZE        (64ULL * 1024ULL * 1024ULL)

#define DCA_OK                 0
#define DCA_INVALID            1
#define DCA_OUTPUT_SMALL       2

#define KERNEL_NAME            "SYSTEM/MyOSKernel.efi"

/* =========================================
   LITTLE-ENDIAN READERS
   ========================================= */

static UINT16 Read16(CONST UINT8 *D)
{
    return (UINT16)(D[0] | ((UINT16)D[1] << 8));
}

static UINT32 Read32(CONST UINT8 *D)
{
    return (UINT32)D[0]
        | ((UINT32)D[1] << 8)
        | ((UINT32)D[2] << 16)
        | ((UINT32)D[3] << 24);
}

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
/* =========================================
   FILE HELPERS
   ========================================= */

static EFI_STATUS ReadExact(
    EFI_FILE_PROTOCOL *File,
    VOID *Buffer,
    UINTN Size
)
{
    UINT8 *Bytes = (UINT8 *)Buffer;
    UINTN Total = 0;

    while (Total < Size)
    {
        UINTN Amount = Size - Total;

        EFI_STATUS Status =
            File->Read(File, &Amount, Bytes + Total);

        if (EFI_ERROR(Status))
            return Status;

        if (Amount == 0)
            return EFI_END_OF_FILE;

        Total += Amount;
    }

    return EFI_SUCCESS;
}

static BOOLEAN NameMatches(
    CONST CHAR8 *Name,
    UINTN NameSize,
    CONST CHAR8 *Expected
)
{
    UINTN ExpectedSize = 0;

    while (Expected[ExpectedSize] != '\0')
        ExpectedSize++;

    if (NameSize != ExpectedSize)
        return FALSE;

    for (UINTN i = 0; i < NameSize; i++)
    {
        if (Name[i] != Expected[i])
            return FALSE;
    }

    return TRUE;
}

/* =========================================
   DCA-1 DECOMPRESSOR
   ========================================= */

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

    while (InPos < InputSize)
    {
        UINT8 Control = Input[InPos++];
        UINT8 Type = Control >> 6;

        UINTN Length;
        UINTN Distance;

        if (Type == 0)
        {
            Length = (Control & 0x3F) + 1;

            if (Length > InputSize - InPos)
                return DCA_INVALID;

            if (OutPos > OutputCapacity ||
                Length > OutputCapacity - OutPos)
                return DCA_OUTPUT_SMALL;

            for (UINTN i = 0; i < Length; i++)
                Output[OutPos++] = Input[InPos++];
        }
        else if (Type == 1)
        {
            UINT8 Value;

            Length = (Control & 0x3F) + 3;

            if (InPos >= InputSize)
                return DCA_INVALID;

            if (OutPos > OutputCapacity ||
                Length > OutputCapacity - OutPos)
                return DCA_OUTPUT_SMALL;

            Value = Input[InPos++];

            for (UINTN i = 0; i < Length; i++)
                Output[OutPos++] = Value;
        }
        else if (Type == 2)
        {
            Length = (Control & 0x3F) + 3;

            if (InPos >= InputSize)
                return DCA_INVALID;

            Distance = Input[InPos++];

            if (Distance == 0 || Distance > OutPos)
                return DCA_INVALID;

            if (OutPos > OutputCapacity ||
                Length > OutputCapacity - OutPos)
                return DCA_OUTPUT_SMALL;

            for (UINTN i = 0; i < Length; i++)
            {
                Output[OutPos] = Output[OutPos - Distance];
                OutPos++;
            }
        }
        else
        {
            return DCA_INVALID;
        }
    }

    *OutputSize = OutPos;

    return DCA_OK;
}

/* =========================================
   CRC32
   ========================================= */

static UINT32 Crc32Update(
    UINT32 Crc,
    CONST UINT8 *Data,
    UINTN Size
)
{
    for (UINTN i = 0; i < Size; i++)
    {
        Crc ^= Data[i];

        for (UINTN Bit = 0; Bit < 8; Bit++)
        {
            if (Crc & 1)
                Crc = (Crc >> 1) ^ 0xEDB88320;
            else
                Crc >>= 1;
        }
    }

    return Crc;
}

/* =========================================
   EXTRACT KERNEL FROM DCF5
   ========================================= */

static EFI_STATUS ExtractKernel(
    EFI_FILE_PROTOCOL *Archive,
    UINT8 **KernelBuffer,
    UINTN *KernelBufferSize
)
{
    EFI_STATUS Status;

    UINT8 Header[DCF5_HEADER_SIZE];
    UINT8 Entry[DCF5_ENTRY_SIZE];
    UINT8 Name[DCF5_MAX_NAME_SIZE];

    UINT32 EntryCount;
    UINT64 DirectorySize;
    UINT64 DataSize;

    UINT64 DirectoryConsumed = 0;
    UINT64 PackedSum = 0;

    UINT64 TargetPackedOffset = 0;
    UINT64 TargetPackedSize = 0;
    UINT64 TargetOriginalSize = 0;

    UINT32 TargetChecksum = 0;

    BOOLEAN TargetFound = FALSE;

    UINT8 *Kernel = NULL;
    UINT8 *Compressed = NULL;
    UINT8 *ChunkOutput = NULL;

    UINT64 FileOutput = 0;
    UINT64 PackedRemaining = 0;

    UINT32 Crc = 0xFFFFFFFF;

    *KernelBuffer = NULL;
    *KernelBufferSize = 0;

    Print(L"\nOpening DCF5 archive...\n");

    Status = ReadExact(Archive, Header, sizeof(Header));

    if (EFI_ERROR(Status))
        return Status;

    if (Header[0] != 'D' ||
        Header[1] != 'C' ||
        Header[2] != 'F' ||
        Header[3] != '5')
    {
        Print(L"ERROR: Invalid DCF5 archive magic.\n");
        return EFI_UNSUPPORTED;
    }

    if (Read16(&Header[4]) != 1 ||
        Read16(&Header[6]) != 0)
    {
        Print(L"ERROR: Unsupported DCF5 version.\n");
        return EFI_UNSUPPORTED;
    }

    EntryCount = Read32(&Header[8]);
    DirectorySize = Read64(&Header[12]);
    DataSize = Read64(&Header[20]);

    if (DirectorySize > MAX_KERNEL_SIZE ||
        EntryCount > (UINTN)DirectorySize / (DCF5_ENTRY_SIZE + 1))
    {
        Print(L"ERROR: Invalid DCF5 directory size.\n");
        return EFI_COMPROMISED_DATA;
    }

    Print(L"DCF5 version verified.\n");
    Print(L"Directory entries: %u\n", EntryCount);

    /* Read directory and locate the kernel. */

    for (UINT32 Index = 0; Index < EntryCount; Index++)
    {
        UINT8 Kind;
        UINT8 Method;
        UINT16 NameSize;

        UINT64 OriginalSize;
        UINT64 PackedSize;

        UINT32 Checksum;

        if (DirectoryConsumed > DirectorySize ||
            DirectorySize - DirectoryConsumed < DCF5_ENTRY_SIZE)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        Status = ReadExact(Archive, Entry, sizeof(Entry));

        if (EFI_ERROR(Status))
            goto Cleanup;

        DirectoryConsumed += DCF5_ENTRY_SIZE;

        Kind = Entry[0];
        Method = Entry[1];

        NameSize = Read16(&Entry[2]);
        OriginalSize = Read64(&Entry[4]);
        PackedSize = Read64(&Entry[12]);
        Checksum = Read32(&Entry[20]);

        if (NameSize == 0 ||
            NameSize > DCF5_MAX_NAME_SIZE ||
            NameSize > DirectorySize - DirectoryConsumed)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        if (Kind != DCF5_FILE && Kind != DCF5_DIRECTORY)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        Status = ReadExact(Archive, Name, NameSize);

        if (EFI_ERROR(Status))
            goto Cleanup;

        DirectoryConsumed += NameSize;

        if (Kind == DCF5_DIRECTORY)
        {
            if (Method != DCF5_METHOD_STORED ||
                OriginalSize != 0 ||
                PackedSize != 0 ||
                Checksum != 0)
            {
                Status = EFI_COMPROMISED_DATA;
                goto Cleanup;
            }

            continue;
        }

        if (Method != DCF5_METHOD_CHUNKED)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        if (PackedSize > (~(UINT64)0) - PackedSum)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        if (!TargetFound &&
            NameMatches((CONST CHAR8 *)Name, NameSize, KERNEL_NAME))
        {
            TargetFound = TRUE;

            TargetPackedOffset = PackedSum;
            TargetPackedSize = PackedSize;
            TargetOriginalSize = OriginalSize;
            TargetChecksum = Checksum;

            Print(L"\nFound kernel in DCF5 directory!\n");
            Print(L"Original size: %lu bytes\n", OriginalSize);
            Print(L"Packed size: %lu bytes\n", PackedSize);
        }

        PackedSum += PackedSize;
    }

    if (DirectoryConsumed != DirectorySize ||
        PackedSum != DataSize)
    {
        Print(L"ERROR: DCF5 directory/data size mismatch.\n");
        Status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    if (!TargetFound)
    {
        Print(L"ERROR: SYSTEM/MyOSKernel.efi not found.\n");
        Status = EFI_NOT_FOUND;
        goto Cleanup;
    }

    if (TargetOriginalSize == 0 ||
        TargetOriginalSize > MAX_KERNEL_SIZE ||
        TargetOriginalSize > (UINT64)(~(UINTN)0) ||
        TargetPackedSize < DCF5_CHUNK_HEADER_SIZE)
    {
        Print(L"ERROR: Kernel size is invalid.\n");
        Status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    /* Calculate the kernel's position in the archive. */

    if (DirectorySize > (~(UINT64)0) - DCF5_HEADER_SIZE)
    {
        Status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    UINT64 DataStart = DCF5_HEADER_SIZE + DirectorySize;

    if (TargetPackedOffset > (~(UINT64)0) - DataStart)
    {
        Status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    UINT64 KernelPosition = DataStart + TargetPackedOffset;

    Print(L"\nLocating compressed kernel data...\n");

    Status = Archive->SetPosition(Archive, KernelPosition);

    if (EFI_ERROR(Status))
        goto Cleanup;

    /* Allocate kernel and temporary chunk buffers. */

    Status = gBS->AllocatePool(
        EfiLoaderData,
        (UINTN)TargetOriginalSize,
        (VOID **)&Kernel
    );

    if (EFI_ERROR(Status))
        goto Cleanup;

    Status = gBS->AllocatePool(
        EfiLoaderData,
        DCF5_CHUNK_SIZE,
        (VOID **)&Compressed
    );

    if (EFI_ERROR(Status))
        goto Cleanup;

    Status = gBS->AllocatePool(
        EfiLoaderData,
        DCF5_CHUNK_SIZE,
        (VOID **)&ChunkOutput
    );

    if (EFI_ERROR(Status))
        goto Cleanup;

    PackedRemaining = TargetPackedSize;

    Print(L"Extracting kernel chunks...\n");

    while (PackedRemaining > 0)
    {
        UINT8 ChunkHeader[DCF5_CHUNK_HEADER_SIZE];

        UINT8 ChunkMethod;

        UINT32 RawSize;
        UINT32 CompressedSize;

        UINTN ActualOutputSize = 0;

        if (PackedRemaining < DCF5_CHUNK_HEADER_SIZE)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        Status = ReadExact(
            Archive,
            ChunkHeader,
            sizeof(ChunkHeader)
        );

        if (EFI_ERROR(Status))
            goto Cleanup;

        PackedRemaining -= DCF5_CHUNK_HEADER_SIZE;

        ChunkMethod = ChunkHeader[0];
        RawSize = Read32(&ChunkHeader[1]);
        CompressedSize = Read32(&ChunkHeader[5]);

        if (RawSize == 0 ||
            RawSize > DCF5_CHUNK_SIZE ||
            CompressedSize == 0 ||
            CompressedSize > DCF5_CHUNK_SIZE ||
            CompressedSize > PackedRemaining)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        if (FileOutput > TargetOriginalSize ||
            RawSize > TargetOriginalSize - FileOutput)
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        if (ChunkMethod == DCF5_METHOD_STORED)
        {
            if (CompressedSize != RawSize)
            {
                Status = EFI_COMPROMISED_DATA;
                goto Cleanup;
            }

            Status = ReadExact(
                Archive,
                ChunkOutput,
                RawSize
            );

            if (EFI_ERROR(Status))
                goto Cleanup;

            ActualOutputSize = RawSize;
        }
        else if (ChunkMethod == DCF5_METHOD_DCA)
        {
            Status = ReadExact(
                Archive,
                Compressed,
                CompressedSize
            );

            if (EFI_ERROR(Status))
                goto Cleanup;

            if (DcaDecompress(
                    Compressed,
                    CompressedSize,
                    ChunkOutput,
                    DCF5_CHUNK_SIZE,
                    &ActualOutputSize
                ) != DCA_OK ||
                ActualOutputSize != RawSize)
            {
                Print(L"ERROR: Kernel DCA decompression failed.\n");
                Status = EFI_COMPROMISED_DATA;
                goto Cleanup;
            }
        }
        else
        {
            Status = EFI_COMPROMISED_DATA;
            goto Cleanup;
        }

        CopyMem(
            Kernel + (UINTN)FileOutput,
            ChunkOutput,
            ActualOutputSize
        );

        Crc = Crc32Update(
            Crc,
            ChunkOutput,
            ActualOutputSize
        );

        FileOutput += ActualOutputSize;
        PackedRemaining -= CompressedSize;
    }

    Crc ^= 0xFFFFFFFF;

    if (FileOutput != TargetOriginalSize)
    {
        Print(L"ERROR: Kernel size verification failed.\n");
        Status = EFI_COMPROMISED_DATA;
        goto Cleanup;
    }

    Print(L"Kernel size verified.\n");

    if (Crc != TargetChecksum)
    {
        Print(L"ERROR: Kernel CRC32 verification failed.\n");
        Status = EFI_CRC_ERROR;
        goto Cleanup;
    }

    Print(L"Kernel CRC32 verified!\n");
    Print(L"Kernel successfully extracted into memory!\n");

    *KernelBuffer = Kernel;
    *KernelBufferSize = (UINTN)TargetOriginalSize;

    Kernel = NULL;

    Status = EFI_SUCCESS;

Cleanup:

    if (Kernel != NULL)
        gBS->FreePool(Kernel);

    if (Compressed != NULL)
        gBS->FreePool(Compressed);

    if (ChunkOutput != NULL)
        gBS->FreePool(ChunkOutput);

    return Status;
}

/* =========================================
   MYOS DCF5 BOOTLOADER
   ========================================= */

EFI_STATUS EFIAPI UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable
)
{
    EFI_STATUS Status;

    EFI_LOADED_IMAGE_PROTOCOL *LoadedImage = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *FileSystem = NULL;

    EFI_FILE_PROTOCOL *Root = NULL;
    EFI_FILE_PROTOCOL *Archive = NULL;

    EFI_DEVICE_PATH_PROTOCOL *ArchivePath = NULL;

    EFI_HANDLE KernelHandle = NULL;

    UINT8 *KernelBuffer = NULL;
    UINTN KernelBufferSize = 0;

    UINTN ExitDataSize = 0;
    CHAR16 *ExitData = NULL;

    SystemTable->ConOut->ClearScreen(SystemTable->ConOut);

    SystemTable->ConOut->SetAttribute(
        SystemTable->ConOut,
        EFI_WHITE | EFI_BACKGROUND_BLUE
    );

    Print(L"\n");
    Print(L"========================================\n");
    Print(L"             WELCOME TO MyOS             \n");
    Print(L"========================================\n\n");

    Print(L"MyOS DCF5 Bootloader\n");
    Print(L"Version 0.3\n\n");

    Print(L"Initializing boot device...\n");

    Status = gBS->HandleProtocol(
        ImageHandle,
        &gEfiLoadedImageProtocolGuid,
        (VOID **)&LoadedImage
    );

    if (EFI_ERROR(Status) || LoadedImage == NULL)
    {
        Print(L"ERROR: Cannot identify boot device.\n");
        return EFI_ERROR(Status) ? Status : EFI_NOT_FOUND;
    }

    Status = gBS->HandleProtocol(
        LoadedImage->DeviceHandle,
        &gEfiSimpleFileSystemProtocolGuid,
        (VOID **)&FileSystem
    );

    if (EFI_ERROR(Status) || FileSystem == NULL)
    {
        Print(L"ERROR: Boot filesystem unavailable.\n");
        return EFI_ERROR(Status) ? Status : EFI_NOT_FOUND;
    }

    Print(L"Boot filesystem found!\n");

    Status = FileSystem->OpenVolume(FileSystem, &Root);

    if (EFI_ERROR(Status))
    {
        Print(L"ERROR: Cannot open boot volume.\n");
        return Status;
    }

    Status = Root->Open(
        Root,
        &Archive,
        MYOS_DCF_PATH,
        EFI_FILE_MODE_READ,
        0
    );

    if (EFI_ERROR(Status))
    {
        Print(L"ERROR: MyOS.dcf could not be opened.\n");
        goto Finish;
    }

    Print(L"MyOS.dcf opened!\n");

    Status = ExtractKernel(
        Archive,
        &KernelBuffer,
        &KernelBufferSize
    );

    if (EFI_ERROR(Status))
    {
        Print(L"\nERROR: Kernel extraction failed.\n");
        Print(L"Status: %r\n", Status);
        goto Finish;
    }

    Print(L"\n========================================\n");
    Print(L"      LOADING KERNEL FROM MEMORY         \n");
    Print(L"========================================\n");

    /*
       Associate the memory-loaded kernel with the boot device.
       The kernel uses LoadedImage->DeviceHandle to reopen MyOS.dcf.
    */

    ArchivePath = FileDevicePath(
        LoadedImage->DeviceHandle,
        MYOS_DCF_DEVICE_PATH
    );

    if (ArchivePath == NULL)
    {
        Print(L"ERROR: Could not create archive device path.\n");
        Status = EFI_OUT_OF_RESOURCES;
        goto Finish;
    }

    Status = gBS->LoadImage(
        FALSE,
        ImageHandle,
        ArchivePath,
        KernelBuffer,
        KernelBufferSize,
        &KernelHandle
    );

    gBS->FreePool(ArchivePath);
    ArchivePath = NULL;

    if (EFI_ERROR(Status))
    {
        Print(L"ERROR: UEFI could not load the extracted kernel.\n");
        Print(L"Status: %r\n", Status);
        goto Finish;
    }

    Print(L"Kernel loaded by UEFI!\n");
    Print(L"Starting MyOS...\n\n");

    Status = gBS->StartImage(
        KernelHandle,
        &ExitDataSize,
        &ExitData
    );

    if (ExitData != NULL)
        gBS->FreePool(ExitData);

    ExitData = NULL;

    Print(L"\nMyOS kernel returned.\n");
    Print(L"Status: %r\n", Status);

    gBS->UnloadImage(KernelHandle);
    KernelHandle = NULL;

Finish:

    if (ArchivePath != NULL)
        gBS->FreePool(ArchivePath);

    if (KernelHandle != NULL)
        gBS->UnloadImage(KernelHandle);

    if (KernelBuffer != NULL)
        gBS->FreePool(KernelBuffer);

    if (Archive != NULL)
        Archive->Close(Archive);

    if (Root != NULL)
        Root->Close(Root);

    Print(L"\nBootloader finished.\n");
    Print(L"Press any key to exit.\n");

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

    return Status;
}

