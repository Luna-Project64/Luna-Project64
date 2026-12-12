#pragma once
#include <Common/MemoryManagement.h>
#include <cstdlib>
#include <new>
#include <utility>

inline void * AllocateLowPages(size_t size, bool executable = false)
{
    void * Storage = AllocateAddressSpace(size);
    if (Storage == nullptr)
    {
        return nullptr;
    }
    if (CommitMemory(Storage, size, executable ? MEM_EXECUTE_READWRITE : MEM_READWRITE) == nullptr)
    {
        FreeAddressSpace(Storage, size);
        return nullptr;
    }
    return Storage;
}

inline void FreeLowPages(void * Storage, size_t size)
{
    FreeAddressSpace(Storage, size);
}

template <class T>
T & NewLowStatic()
{
    void * Storage = AllocateLowPermanent(sizeof(T), alignof(T));
    if (Storage == nullptr)
    {
        throw std::bad_alloc();
    }
    return *new (Storage) T();
}

constexpr size_t LowObjectSlots = 2;

template <class T, size_t Count>
class CLowSlots
{
public:
    template <class... Args>
    T * Acquire(Args &&... args)
    {
        for (Slot & Entry : m_Slots)
        {
            if (!Entry.InUse)
            {
                Entry.InUse = true;
                return new (&Entry.Storage) T(std::forward<Args>(args)...);
            }
        }
        abort();
    }

    void Release(T * Object)
    {
        for (Slot & Entry : m_Slots)
        {
            if (static_cast<void *>(&Entry.Storage) == static_cast<void *>(Object))
            {
                Object->~T();
                Entry.InUse = false;
                return;
            }
        }
        abort();
    }

private:
    struct Slot
    {
        alignas(T) unsigned char Storage[sizeof(T)];
        bool InUse;
    };

    Slot m_Slots[Count];
};

enum class LowTag
{
    Registers,
    NextTimer,
    TLBLoadAddress,
    TLBStoreAddress,
    MemoryStack,
    HalfLine,
    DoSomething,
};

template <class T, LowTag Tag>
class CLowObject
{
public:
    template <class... Args>
    explicit CLowObject(Args &&... args) :
        m_Object(Slots().Acquire(std::forward<Args>(args)...))
    {
    }

    ~CLowObject()
    {
        Slots().Release(m_Object);
    }

    T & Get() { return *m_Object; }

private:
    CLowObject(const CLowObject &);
    CLowObject & operator=(const CLowObject &);

    static CLowSlots<T, LowObjectSlots> & Slots()
    {
        static CLowSlots<T, LowObjectSlots> & Pool = NewLowStatic<CLowSlots<T, LowObjectSlots>>();
        return Pool;
    }

    T * m_Object;
};
