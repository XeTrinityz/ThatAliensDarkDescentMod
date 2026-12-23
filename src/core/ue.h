#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include "tadm.h"

// Engine layouts for UE 4.27.2 as this game ships it. These are the only compiled offsets we trust.
// Game classes are read through reflect::Offset instead, so a patch can't move them under us.
namespace tadm::ue
{
    struct UObject;
    struct UField;
    struct UClass;
    struct UStruct;
    struct UFunction;
    struct FField;
    struct FProperty;

    struct FName
    {
        int32_t ComparisonIndex;
        uint32_t Number;
    };
    static_assert(sizeof(FName) == 0x8);

    // Centimetres, with Z up.
    struct FVector
    {
        float X = 0;
        float Y = 0;
        float Z = 0;
    };
    static_assert(sizeof(FVector) == 0xC);

    // Degrees.
    struct FRotator
    {
        float Pitch = 0;
        float Yaw = 0;
        float Roll = 0;
    };
    static_assert(sizeof(FRotator) == 0xC);

    // One point of a curve. A UCurveFloat keeps them in FloatCurve.Keys.
    struct FRichCurveKey
    {
        uint8_t interpMode;
        uint8_t tangentMode;
        uint8_t tangentWeightMode;
        float time;
        float value;
        float arriveTangent;
        float arriveTangentWeight;
        float leaveTangent;
        float leaveTangentWeight;
    };
    static_assert(sizeof(FRichCurveKey) == 0x1C);

    // Rotation is a quaternion, X Y Z W.
    struct alignas(16) FTransform
    {
        float Rotation[4]{0, 0, 0, 1};
        FVector Translation;
        float Pad0 = 0;
        FVector Scale3D{1, 1, 1};
        float Pad1 = 0;
    };
    static_assert(sizeof(FTransform) == 0x30);

    // The engine's string. We only build these to pass into functions, pointing at a buffer of our own that the
    // engine copies from. Num counts the terminating zero.
    struct FString
    {
        const wchar_t* Data;
        int32_t Num;
        int32_t Max;
    };
    static_assert(sizeof(FString) == 0x10);

    // The engine's display text: a shared pointer to its data plus flags. Only ever filled in by the engine and
    // handed back to it.
    struct alignas(8) FText
    {
        uint8_t Bytes[0x18];
    };

    // The engine's dynamic array, as laid out in memory. We only ever read these.
    template <class T>
    struct TArray
    {
        T* Data;
        int32_t Num;
        int32_t Max;
    };
    static_assert(sizeof(TArray<int>) == 0x10);

    struct FUObjectItem
    {
        UObject* Object;
        int32_t Flags;
        int32_t ClusterRootIndex;
        int32_t SerialNumber;
    };
    static_assert(sizeof(FUObjectItem) == 0x18);

    struct FChunkedFixedUObjectArray
    {
        static constexpr int32_t ElementsPerChunk = 64 * 1024;

        FUObjectItem** Objects;
        FUObjectItem* PreAllocatedObjects;
        int32_t MaxElements;
        int32_t NumElements;
        int32_t MaxChunks;
        int32_t NumChunks;
    };

    struct FNamePool
    {
        static constexpr uint32_t MaxBlocks = 8192;
        static constexpr uint32_t Stride = 2;
        static constexpr uint32_t BlockSize = Stride * 65536;

        void* Lock;
        uint32_t CurrentBlock;
        uint32_t CurrentByteCursor;
        uint8_t* Blocks[MaxBlocks];
    };
    static_assert(offsetof(FNamePool, Blocks) == 0x10);

    // Field offsets. Kept as numbers because the engine types inherit in ways offsetof can't check.
    namespace off
    {
        inline constexpr size_t ObjectVTable = 0x0;
        inline constexpr size_t ObjectFlags = 0x8;
        inline constexpr size_t ObjectIndex = 0xC;
        inline constexpr size_t ObjectClass = 0x10;
        inline constexpr size_t ObjectName = 0x18;
        inline constexpr size_t ObjectOuter = 0x20;

        inline constexpr size_t FieldNext = 0x28;

        inline constexpr size_t StructSuper = 0x40;
        inline constexpr size_t StructChildren = 0x48;
        inline constexpr size_t StructChildProperties = 0x50;
        inline constexpr size_t StructSize = 0x58;

        inline constexpr size_t ClassDefaultObject = 0x118;

        inline constexpr size_t FunctionFunc = 0xD8;

        inline constexpr size_t FFieldClass = 0x8;
        inline constexpr size_t FFieldNext = 0x20;
        inline constexpr size_t FFieldName = 0x28;

        inline constexpr size_t PropertyElementSize = 0x3C;
        inline constexpr size_t PropertyFlags = 0x40;
        inline constexpr size_t PropertyOffset = 0x4C;
        // FStructProperty::Struct, right after FProperty's 0x78 bytes.
        inline constexpr size_t StructPropertyStruct = 0x78;
        inline constexpr size_t BoolPropertyByteOffset = 0x79;
        inline constexpr size_t BoolPropertyFieldMask = 0x7B;
        // FArrayProperty: the property every element is.
        inline constexpr size_t ArrayPropertyInner = 0x78;
        // FMapProperty: the key and value properties, then where the value sits in an element and how big one is.
        inline constexpr size_t MapPropertyValue = 0x80;
        inline constexpr size_t MapPropertyValueOffset = 0x88;
        inline constexpr size_t MapPropertyElementSize = 0x9C;

        // FFrame::MostRecentPropertyAddress. Once a native function has read an out parameter, this points at it.
        inline constexpr size_t FrameMostRecentPropertyAddress = 0x38;

        inline constexpr int ProcessEventIndex = 0x44;

        // TSet's sparse array keeps its count of freed elements after the data and its allocation bits.
        inline constexpr size_t SetNumFreeIndices = 0x34;
        // Its allocation bits sit inline after the data, or on the heap once there are more than 128.
        inline constexpr size_t SetAllocationInline = 0x10;
        inline constexpr size_t SetAllocationHeap = 0x20;

        inline constexpr int32_t ClassDefaultObjectFlag = 0x10;
        inline constexpr int32_t ArchetypeObjectFlag = 0x20;
        // EInternalObjectFlags on FUObjectItem.
        inline constexpr int32_t PendingKill = 1 << 29;
        inline constexpr int32_t Unreachable = 1 << 28;
        inline constexpr int32_t AsyncLoading = 1 << 27;
    }

    // TSoftObjectPtr and TSoftClassPtr as the engine lays them out: a weak pointer, a tag, then the asset's path.
    struct FSoftObjectPtr
    {
        int32_t index = -1;
        int32_t serial = 0;
        int32_t tag = 0;
        int32_t pad = 0;
        FName asset{};
        FString sub{};
    };
    static_assert(sizeof(FSoftObjectPtr) == 0x28);

    template <class T>
    T Read(const void* base, size_t offset)
    {
        T value;
        std::memcpy(&value, static_cast<const uint8_t*>(base) + offset, sizeof(T));
        return value;
    }

    // A TMap or TSet's elements, read straight from its sparse array. Only for ones the game never removes from, so
    // every element is in use. Empty when there are none or some were freed.
    template <class Element>
    std::span<Element> SetElements(const void* base, size_t offset)
    {
        const auto data = Read<TArray<Element>>(base, offset);
        if (!data.Data || data.Num <= 0 || Read<int32_t>(base, offset + off::SetNumFreeIndices) != 0)
            return {};
        return {data.Data, static_cast<size_t>(data.Num)};
    }

    // A TMap or TSet's elements in use, read from its sparse array, skipping the ones the game freed.
    template <class Element>
    std::vector<Element> LiveElements(const void* base, size_t offset)
    {
        const auto set = static_cast<const uint8_t*>(base) + offset;
        const auto data = Read<TArray<Element>>(set, 0);
        const auto heap = Read<const uint32_t*>(set, off::SetAllocationHeap);
        const auto bits = heap ? heap : reinterpret_cast<const uint32_t*>(set + off::SetAllocationInline);
        std::vector<Element> live;
        for (int32_t i = 0; data.Data && i < data.Num; ++i)
            if (bits[i / 32] >> (i % 32) & 1)
                live.push_back(data.Data[i]);
        return live;
    }

    inline UClass* ClassOf(const UObject* object)
    {
        return Read<UClass*>(object, off::ObjectClass);
    }

    inline UObject* OuterOf(const UObject* object)
    {
        return Read<UObject*>(object, off::ObjectOuter);
    }

    inline FName NameOf(const UObject* object)
    {
        return Read<FName>(object, off::ObjectName);
    }

    inline UStruct* SuperOf(const UStruct* type)
    {
        return Read<UStruct*>(type, off::StructSuper);
    }

    inline FField* ChildPropertiesOf(const UStruct* type)
    {
        return Read<FField*>(type, off::StructChildProperties);
    }

    inline FField* NextOf(const FField* field)
    {
        return Read<FField*>(field, off::FFieldNext);
    }

    inline FName NameOf(const FField* field)
    {
        return Read<FName>(field, off::FFieldName);
    }

    inline int32_t OffsetOf(const FProperty* property)
    {
        return Read<int32_t>(property, off::PropertyOffset);
    }

    inline void** VTableOf(const UObject* object)
    {
        return Read<void**>(object, off::ObjectVTable);
    }
}
