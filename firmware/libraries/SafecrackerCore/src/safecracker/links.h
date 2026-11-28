// Host links: reading lines from a byte stream, and choosing which link the
// robot obeys. The same JSON Lines protocol runs on USB and on TCP (F11), and
// "the firmware takes commands from whichever link sent the latest hello and
// streams data to it" (dashboard document, "Switching links").
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "safecracker/hal.h"
#include "safecracker/protocol.h"

namespace safecracker {

// Collects bytes into lines of at most kMaxLine bytes. A longer line is
// dropped up to its newline. Empty lines and carriage returns are skipped.
class LineReader {
 public:
  // Takes one byte. True when line() holds a complete line.
  bool feed(uint8_t byte);
  // No byte of a line has arrived yet. An Improv packet can start only here.
  bool atLineStart() const { return used_ == 0 && !overflow_; }
  const char* line() const { return buf_; }
  size_t length() const { return len_; }
  // Lines dropped because they were too long.
  uint32_t dropped() const { return dropped_; }
  void reset();

 private:
  char buf_[kMaxLine + 1] = {};
  size_t used_ = 0;
  size_t len_ = 0;
  bool overflow_ = false;
  uint32_t dropped_ = 0;
};

// TCP port of the protocol on the robot and on the simulator. It is in the
// Dynamic Ports range, 49152 to 65535, which is "set aside for local and
// dynamic use" and needs no assignment (RFC 6335, section 8.1.2); the number
// inside that range is arbitrary. The host learns the port from the DNS-SD
// service record, so the number is typed only when discovery fails.
constexpr uint16_t kDefaultTcpPort = 50505;

// The USB port and each TCP client are one link each. Two TCP clients are
// served so that a new connection is not refused while an old one is still
// open. The number is fixed at build time, as the Modbus TCP implementation
// guide allows (4.2.1) and as RepRapFirmware does (NumTelnetResponders = 2).
constexpr size_t kMaxLinks = 3;

// The queue of lines from the state machine's task to the task that sends
// them (the Target layer's OutboundLines). Each line costs its length plus
// kQueuedLineOverhead: 4 bytes in which a FreeRTOS message buffer stores
// the length on a 32-bit processor (message_buffer.h), and 1 for the link.
//
// The size is judgment inside two bounds. The lower bound is the largest
// answer to one message, the answer to `hello`: about 2.7 kB with today's
// settings, and a host test fails when it no longer fits. Above that, a
// larger queue only means fewer live samples dropped while the sending task
// is held up, and the host asks for those again with `resend`. The queue is
// the next power of two above the TCP send buffer it empties into
// (CONFIG_LWIP_TCP_SND_BUF_DEFAULT is 5744 in the Nano ESP32's
// sdkconfig.h). ArduPilot likewise counts at most 8192 bytes of transmit
// space for telemetry in one loop (GCS.h, "MIN(_port->txspace(), 8192U)").
constexpr size_t kQueuedLineOverhead = 5;
constexpr size_t kOutboundQueueBytes = 8192;
// The part of the queue that a long answer sent in portions (`resend`)
// leaves free, so that the answer to a message that arrives meanwhile
// still fits. It is the queue's lower bound above, and the same host test
// checks it. ArduPilot keeps a share of its link for other traffic in the
// same way: a requested parameter list may "use at most 30% of bandwidth"
// (GCS_Param.cpp, queued_param_send).
constexpr size_t kAnswerReserveBytes = kOutboundQueueBytes / 2;

// Sends every line to the active link. The Machine makes a link active when
// that link sends `hello`.
class LinkSwitch : public HostLink {
 public:
  // Returns the link's number. The first link added starts as the active one.
  size_t add(HostLink& link);
  void select(size_t link);
  // Safe from any task: the Communication task reads it to choose which TCP
  // client to drop, while the task that owns the state machine selects.
  size_t active() const { return active_.load(); }
  size_t count() const { return count_; }
  void writeLine(const char* line, size_t len) override;
  // The active link's room.
  size_t room() const override;

 private:
  HostLink* links_[kMaxLinks] = {};
  size_t count_ = 0;
  std::atomic<size_t> active_{0};
};

}  // namespace safecracker
