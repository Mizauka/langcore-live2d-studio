#pragma once

#include <malloc.h>
#include <cstdlib>

#include "CubismFramework.hpp"
#include "ICubismAllocator.hpp"

namespace qitide {

class CubismAllocator final : public Csm::ICubismAllocator {
 public:
  void* Allocate(const Csm::csmSizeType size) override {
    return std::malloc(size);
  }

  void Deallocate(void* memory) override {
    std::free(memory);
  }

  void* AllocateAligned(const Csm::csmSizeType size, const Csm::csmUint32 alignment) override {
    const size_t align = alignment < sizeof(void*) ? sizeof(void*) : static_cast<size_t>(alignment);
    return _aligned_malloc(size, align);
  }

  void DeallocateAligned(void* alignedMemory) override {
    _aligned_free(alignedMemory);
  }
};

}  // namespace qitide
