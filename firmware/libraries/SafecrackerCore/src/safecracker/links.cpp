#include "safecracker/links.h"

#include "safecracker/assert.h"

namespace safecracker {

bool LineReader::feed(uint8_t byte) {
  SAFECRACKER_ASSERT(used_ <= kMaxLine);
  if (byte == '\r') {
    return false;
  }
  if (byte != '\n') {
    if (used_ < kMaxLine) {
      buf_[used_++] = static_cast<char>(byte);
    } else {
      overflow_ = true;
    }
    return false;
  }
  const bool complete = !overflow_ && used_ > 0;
  if (overflow_) {
    ++dropped_;
  }
  len_ = used_;
  used_ = 0;
  overflow_ = false;
  if (complete) {
    buf_[len_] = '\0';
  }
  return complete;
}

void LineReader::reset() {
  used_ = 0;
  len_ = 0;
  overflow_ = false;
}

size_t LinkSwitch::add(HostLink& link) {
  SAFECRACKER_ASSERT(count_ < kMaxLinks);
  links_[count_] = &link;
  return count_++;
}

void LinkSwitch::select(size_t link) {
  SAFECRACKER_ASSERT(link < count_);
  active_ = link;
}

void LinkSwitch::writeLine(const char* line, size_t len) {
  SAFECRACKER_ASSERT(line != nullptr);
  const size_t active = active_.load();
  if (active < count_) {
    links_[active]->writeLine(line, len);
  }
}

size_t LinkSwitch::room() const {
  const size_t active = active_.load();
  return active < count_ ? links_[active]->room() : 0;
}

}  // namespace safecracker
