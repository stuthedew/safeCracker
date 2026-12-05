// Where the Wi-Fi network name and passphrase are kept (credentials.h):
// the choice of eFuse key block and the move out of the plain store.
#include "safecracker/credentials.h"

#include <gtest/gtest.h>

#include "sim.h"

using safecracker::chooseHmacKeyBlock;
using safecracker::CredentialMove;
using safecracker::KeyBlockUse;
using safecracker::kKeyBlocks;
using safecracker::moveCredentials;
using safecracker::Status;

namespace {
constexpr KeyBlockUse U = KeyBlockUse::Unused;
constexpr KeyBlockUse H = KeyBlockUse::HmacUp;
constexpr KeyBlockUse O = KeyBlockUse::Other;

// A store whose erase can fail.
class Store : public sim::MemCredentials {
 public:
  Status erase() override {
    return eraseResult == Status::Ok ? sim::MemCredentials::erase()
                                     : eraseResult;
  }
  Status eraseResult = Status::Ok;
};
}  // namespace

TEST(Credentials, AKeyAlreadyBurnedIsUsedAgain) {
  const KeyBlockUse blocks[kKeyBlocks] = {U, O, U, H, U, U};
  EXPECT_EQ(chooseHmacKeyBlock(blocks), 3);
}

TEST(Credentials, OtherwiseTheFirstUnusedBlock) {
  const KeyBlockUse blocks[kKeyBlocks] = {O, O, U, U, O, U};
  EXPECT_EQ(chooseHmacKeyBlock(blocks), 2);
}

// Blocks that hold anything else, such as a key for re-enabling JTAG, are
// never chosen.
TEST(Credentials, NoBlockWhenEveryOneHoldsSomethingElse) {
  const KeyBlockUse blocks[kKeyBlocks] = {O, O, O, O, O, O};
  EXPECT_EQ(chooseHmacKeyBlock(blocks), -1);
}

TEST(Credentials, APasswordFromEarlierFirmwareMovesAndLeavesThePlainStore) {
  Store plain;
  Store encrypted;
  plain.ssid = "home";
  plain.passphrase = "simulator";
  EXPECT_EQ(moveCredentials(plain, encrypted), CredentialMove::Moved);
  EXPECT_EQ(encrypted.ssid, "home");
  EXPECT_EQ(encrypted.passphrase, "simulator");
  EXPECT_TRUE(plain.ssid.empty());
  EXPECT_TRUE(plain.passphrase.empty());
}

TEST(Credentials, NothingToMove) {
  Store plain;
  Store encrypted;
  encrypted.ssid = "home";
  EXPECT_EQ(moveCredentials(plain, encrypted), CredentialMove::Nothing);
  EXPECT_EQ(encrypted.ssid, "home");
}

TEST(Credentials, TheEncryptedStoreWinsAndTheOldCopyIsErased) {
  Store plain;
  Store encrypted;
  plain.ssid = "old";
  plain.passphrase = "old-pass";
  encrypted.ssid = "new";
  encrypted.passphrase = "new-pass";
  EXPECT_EQ(moveCredentials(plain, encrypted), CredentialMove::OldErased);
  EXPECT_EQ(encrypted.ssid, "new");
  EXPECT_EQ(encrypted.passphrase, "new-pass");
  EXPECT_TRUE(plain.ssid.empty());
}

// A copy that fails keeps the old one, so the robot can still join.
TEST(Credentials, AFailedCopyKeepsTheOldOne) {
  Store plain;
  Store encrypted;
  plain.ssid = "home";
  plain.passphrase = "simulator";
  encrypted.saveResult = Status::IoError;
  EXPECT_EQ(moveCredentials(plain, encrypted), CredentialMove::Failed);
  EXPECT_EQ(plain.ssid, "home");
  EXPECT_TRUE(encrypted.ssid.empty());
}

TEST(Credentials, AFailedEraseIsReported) {
  Store plain;
  Store encrypted;
  plain.ssid = "home";
  plain.passphrase = "simulator";
  plain.eraseResult = Status::IoError;
  EXPECT_EQ(moveCredentials(plain, encrypted), CredentialMove::Failed);
  EXPECT_EQ(encrypted.ssid, "home");  // the copy is made all the same
}
