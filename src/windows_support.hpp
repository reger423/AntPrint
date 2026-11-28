#pragma once

namespace antprint {

template<class T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    void reset() noexcept {
        if (pointer_) pointer_->Release();
        pointer_ = nullptr;
    }

    T** put() noexcept {
        reset();
        return &pointer_;
    }

    [[nodiscard]] T* get() const noexcept { return pointer_; }
    [[nodiscard]] T* operator->() const noexcept { return pointer_; }
    [[nodiscard]] explicit operator bool() const noexcept { return pointer_ != nullptr; }

private:
    T* pointer_{};
};

} // namespace antprint
