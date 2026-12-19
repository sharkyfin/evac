#pragma once

#include "PointerOperations.hpp"

class ControlBlock {
private:
    int strongCount = 1;
    // Одна слабая ссылка удерживает блок управления, пока не завершится удаление объекта.
    int weakCount = 1;

protected:
    ControlBlock() = default;
    virtual void destroyObject() noexcept = 0;

public:
    ControlBlock(const ControlBlock&) = delete;

    virtual ~ControlBlock() = default;

    ControlBlock& operator=(const ControlBlock&) = delete;

    int use_count() const noexcept {
        return strongCount;
    }

    void addStrong() noexcept { ++strongCount; }

    bool tryAddStrong() noexcept {
        if (strongCount == 0) {
            return false;
        }
        ++strongCount;
        return true;
    }

    void releaseStrong() noexcept {
        if (--strongCount == 0) {
            destroyObject();
            releaseWeak();
        }
    }

    void addWeak() noexcept { ++weakCount; }

    void releaseWeak() noexcept {
        if (--weakCount == 0) {
            delete this;
        }
    }
};

template <typename T, typename Deleter>
class PointerControlBlock final : public ControlBlock {
private:
    T* ptr;
    Deleter deleter;

    void destroyObject() noexcept override {
        deleter(ptr);
    }

public:
    PointerControlBlock(T* pointer, Deleter deletion)
        : ptr(pointer), deleter(Move(deletion)) {}
};
