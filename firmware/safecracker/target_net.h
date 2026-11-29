// Target layer, network side: the Wi-Fi station, the stored network name and
// passphrase, the USB port shared by JSON Lines and Improv, the TCP server
// and service discovery (docs/firmware-architecture.md, "Host
// communication"). The logic that uses them is in the Core, where the host
// tests cover it. This file is compiled for the robot only and has not run
// on a board yet; firmware/README.md lists the on-target checks.
#pragma once
#include <Arduino.h>
#include <ESPmDNS.h>
#include <Network.h>
#include <Preferences.h>
#include <SafecrackerCore.h>
#include <WiFi.h>
#include <esp_efuse.h>
#include <esp_partition.h>
#include <hal/hmac_types.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <nvs_sec_provider.h>
#include <string.h>

#include "target_tasks.h"

namespace target {

// The robot's host name is a setting (safecracker/host_name.h); HostNames
// below stores it and hands it to the mDNS component.
// DNS-SD service type "_safecracker._tcp": 11 characters, inside RFC 6763's
// limit of 15.
constexpr char kServiceName[] = "safecracker";
// The TCP clients served at once (safecracker/links.h explains the number).
constexpr size_t kTcpClients = safecracker::kMaxLinks - 1;

// The name the robot gives its DHCP server. The interface takes at most 32
// bytes (ESP-IDF, esp_netif_set_hostname), and a name the mDNS component
// lengthened after a conflict may be longer, so it is cut to fit.
inline void setDhcpHostName(const char* name) {
  char dhcpName[safecracker::kHostNameSetMax + 1];
  (void)snprintf(dhcpName, sizeof(dhcpName), "%s", name);
  (void)WiFi.setHostname(dhcpName);
}

// Wi-Fi station through the Arduino core's WiFi library.
class EspWifi : public safecracker::WifiStation {
 public:
  // Station mode only (F11). The driver keeps its configuration in memory
  // only, so it never writes flash by itself: persistent(false) selects
  // WIFI_STORAGE_RAM (WiFiGeneric.cpp). Power saving off: setSleep(false).
  // The core reconnects by itself after a disconnect (STA.cpp,
  // _is_staReconnectableReason); setAutoReconnect(true) is its default and is
  // set here so the behavior does not depend on that default.
  bool begin(const char* hostName) {
    WiFi.persistent(false);
    setDhcpHostName(hostName);
    if (!WiFi.mode(WIFI_STA)) {
      return false;
    }
    (void)WiFi.setAutoReconnect(true);
    return WiFi.setSleep(false);
  }

  // Leaves the present network, or stops an attempt to join one, before the
  // new name is set: the driver refuses a new configuration while it is
  // connecting (esp_wifi.h, esp_wifi_set_config: "ESP_ERR_WIFI_STATE: WiFi
  // still connecting"). This can wait up to 1 s, so it is called only with
  // the driver disabled.
  safecracker::Status join(const char* ssid, const char* passphrase) override {
    (void)WiFi.disconnect(false, false, 1000);
    const bool open = passphrase == nullptr || passphrase[0] == '\0';
    const wl_status_t s = WiFi.begin(ssid, open ? nullptr : passphrase);
    return s == WL_CONNECT_FAILED ? safecracker::Status::IoError
                                  : safecracker::Status::Ok;
  }
  // The core sets WL_CONNECTED when the station has an IP address (STA.cpp,
  // ARDUINO_EVENT_WIFI_STA_GOT_IP).
  bool online() override { return WiFi.status() == WL_CONNECTED; }
  bool address(char* out, size_t size) override {
    if (!online()) {
      return false;
    }
    const IPAddress ip = WiFi.localIP();
    (void)snprintf(out, size, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    return true;
  }
  // The driver also refuses a scan while it is connecting (esp_wifi.h,
  // esp_wifi_scan_start), so an attempt under way is stopped first.
  safecracker::Status startScan() override {
    if (!online()) {
      (void)WiFi.disconnect(false, false, 0);
    }
    return WiFi.scanNetworks(true) == WIFI_SCAN_FAILED
               ? safecracker::Status::IoError
               : safecracker::Status::Ok;
  }
  int scanCount() override {
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) {
      return -1;
    }
    return n < 0 ? 0 : n;
  }
  bool scanResult(int index, safecracker::WifiNetwork& out) override {
    if (index < 0 || index >= WiFi.scanComplete()) {
      return false;
    }
    const uint8_t i = static_cast<uint8_t>(index);
    (void)snprintf(out.ssid, sizeof(out.ssid), "%s", WiFi.SSID(i).c_str());
    out.rssi = static_cast<int8_t>(WiFi.RSSI(i));
    out.secured = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    return true;
  }
};

// The network name and passphrase as firmware before the encrypted store
// kept them: in the default NVS partition, unencrypted, in their own
// namespace (ESPHome does the same, save_wifi_sta). WifiCredentials below
// reads them once to move them, and uses this store only on a robot whose
// partition table has no encrypted area. They never enter the repository
// (F19).
class NvsCredentials : public safecracker::CredentialStore {
 public:
  bool begin() { return prefs_.begin("wifi", false); }
  safecracker::Status erase() override {
    return prefs_.clear() ? safecracker::Status::Ok
                          : safecracker::Status::IoError;
  }
  bool load(char* ssid, char* passphrase) override {
    ssid[0] = '\0';
    passphrase[0] = '\0';
    if (!prefs_.isKey("ssid")) {
      return false;
    }
    (void)prefs_.getString("ssid", ssid, safecracker::kSsidMax + 1);
    if (prefs_.isKey("pass")) {
      (void)prefs_.getString("pass", passphrase,
                             safecracker::kPassphraseMax + 1);
    }
    return ssid[0] != '\0';
  }
  safecracker::Status save(const char* ssid, const char* passphrase) override {
    const bool ok = prefs_.putString("ssid", ssid) == strlen(ssid) &&
                    prefs_.putString("pass", passphrase) == strlen(passphrase);
    return ok ? safecracker::Status::Ok : safecracker::Status::IoError;
  }

 private:
  Preferences prefs_;
};

// The network name and passphrase in the NVS partition `wifisec`
// (partitions.csv), encrypted with keys derived by the chip's HMAC
// peripheral from a key in an eFuse key block: ESP-IDF's "HMAC
// peripheral-based scheme", which needs no flash encryption (design,
// "Wi-Fi password storage as built"). Uses the NVS calls directly, because
// Arduino's Preferences::begin() opens a partition with the unencrypted
// nvs_flash_init_partition().
class EncryptedNvsCredentials : public safecracker::CredentialStore {
 public:
  static constexpr const char* kPartition = "wifisec";

  // What begin() found, for the start-up log.
  enum class Setup : uint8_t {
    Ready,        // the key was already in its eFuse block
    KeyBurned,    // this start burned a new key: the first start
    NoPartition,  // the partition table has no `wifisec`
    NoKeyBlock,   // every key block holds something else
    Failed,       // a call failed: `error` says which code
  };

  Setup begin() {
    if (esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                 ESP_PARTITION_SUBTYPE_DATA_NVS,
                                 kPartition) == nullptr) {
      return Setup::NoPartition;
    }
    safecracker::KeyBlockUse blocks[safecracker::kKeyBlocks];
    for (int i = 0; i < safecracker::kKeyBlocks; ++i) {
      const auto block = static_cast<esp_efuse_block_t>(EFUSE_BLK_KEY0 + i);
      if (esp_efuse_get_key_purpose(block) == ESP_EFUSE_KEY_PURPOSE_HMAC_UP) {
        blocks[i] = safecracker::KeyBlockUse::HmacUp;
      } else if (esp_efuse_key_block_unused(block)) {
        blocks[i] = safecracker::KeyBlockUse::Unused;
      } else {
        blocks[i] = safecracker::KeyBlockUse::Other;
      }
    }
    const int chosen = safecracker::chooseHmacKeyBlock(blocks);
    if (chosen < 0) {
      return Setup::NoKeyBlock;
    }
    keyBlock_ = chosen;
    const bool burn = blocks[chosen] == safecracker::KeyBlockUse::Unused;
    nvs_sec_config_hmac_t config = {};
    config.hmac_key_id = static_cast<hmac_key_id_t>(HMAC_KEY0 + chosen);
    nvs_sec_scheme_t* scheme = nullptr;
    if (!ok(nvs_sec_provider_register_hmac(&config, &scheme))) {
      return Setup::Failed;
    }
    nvs_sec_cfg_t keys = {};
    if (burn) {
      // Nothing encrypted can be in the partition before its key exists,
      // and the area may hold bytes of an earlier app image (it was part
      // of app1 in the board's default table), so it starts empty.
      if (!ok(nvs_flash_erase_partition(kPartition)) ||
          !ok(nvs_flash_generate_keys_v2(scheme, &keys))) {
        return Setup::Failed;
      }
    } else if (!ok(nvs_flash_read_security_cfg_v2(scheme, &keys))) {
      return Setup::Failed;
    }
    esp_err_t err = nvs_flash_secure_init_partition(kPartition, &keys);
    // ESP-IDF's own recovery for a partition it cannot use (nvs_flash.h).
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      err = nvs_flash_erase_partition(kPartition);
      if (err == ESP_OK) {
        err = nvs_flash_secure_init_partition(kPartition, &keys);
      }
    }
    memset(&keys, 0, sizeof(keys));
    if (!ok(err) || !ok(nvs_open_from_partition(kPartition, "wifi",
                                                NVS_READWRITE, &handle_))) {
      return Setup::Failed;
    }
    open_ = true;
    return burn ? Setup::KeyBurned : Setup::Ready;
  }

  int keyBlock() const { return keyBlock_; }
  esp_err_t error() const { return error_; }

  bool load(char* ssid, char* passphrase) override {
    ssid[0] = '\0';
    passphrase[0] = '\0';
    if (!open_) {
      return false;
    }
    size_t n = safecracker::kSsidMax + 1;
    if (nvs_get_str(handle_, "ssid", ssid, &n) != ESP_OK) {
      ssid[0] = '\0';
      return false;
    }
    n = safecracker::kPassphraseMax + 1;
    if (nvs_get_str(handle_, "pass", passphrase, &n) != ESP_OK) {
      passphrase[0] = '\0';
    }
    return ssid[0] != '\0';
  }
  safecracker::Status save(const char* ssid, const char* passphrase) override {
    const bool ok = open_ && nvs_set_str(handle_, "ssid", ssid) == ESP_OK &&
                    nvs_set_str(handle_, "pass", passphrase) == ESP_OK &&
                    nvs_commit(handle_) == ESP_OK;
    return ok ? safecracker::Status::Ok : safecracker::Status::IoError;
  }
  safecracker::Status erase() override {
    const bool ok = open_ && nvs_erase_all(handle_) == ESP_OK &&
                    nvs_commit(handle_) == ESP_OK;
    return ok ? safecracker::Status::Ok : safecracker::Status::IoError;
  }

 private:
  bool ok(esp_err_t err) {
    error_ = err;
    return err == ESP_OK;
  }
  nvs_handle_t handle_ = 0;
  bool open_ = false;
  int keyBlock_ = -1;
  esp_err_t error_ = ESP_OK;
};

// The store the rest of the firmware uses: the encrypted one, or the old
// unencrypted one on a robot whose partition table has no `wifisec` (one
// updated over the air, which cannot change the table) or where the
// encrypted store could not be set up. begin() moves a network that earlier
// firmware stored and logs what it found; the start-up log is the one place
// that says which store is in use.
class WifiCredentials : public safecracker::CredentialStore {
 public:
  void begin() {
    const bool plainOpen = plain_.begin();
    const EncryptedNvsCredentials::Setup setup = encrypted_.begin();
    using Setup = EncryptedNvsCredentials::Setup;
    switch (setup) {
      case Setup::KeyBurned:
        log_i("Wi-Fi password store: new key burned in eFuse block KEY%d",
              encrypted_.keyBlock());
        break;
      case Setup::Ready:
        break;
      case Setup::NoPartition:
        log_w(
            "Wi-Fi password store: no wifisec partition, so the password "
            "is kept unencrypted; upload once with a programmer to add it "
            "(firmware/README.md)");
        break;
      case Setup::NoKeyBlock:
        log_e(
            "Wi-Fi password store: no free eFuse key block, so the "
            "password is kept unencrypted");
        break;
      case Setup::Failed:
        log_e(
            "Wi-Fi password store: setup failed (%s), so the password is "
            "kept unencrypted",
            esp_err_to_name(encrypted_.error()));
        break;
    }
    if (setup != Setup::Ready && setup != Setup::KeyBurned) {
      active_ = &plain_;
      return;
    }
    active_ = &encrypted_;
    if (!plainOpen) {
      return;
    }
    switch (safecracker::moveCredentials(plain_, encrypted_)) {
      case safecracker::CredentialMove::Nothing:
        break;
      case safecracker::CredentialMove::Moved:
        log_i(
            "Wi-Fi password store: the stored network moved to the "
            "encrypted store");
        break;
      case safecracker::CredentialMove::OldErased:
        log_i("Wi-Fi password store: an old unencrypted copy was erased");
        break;
      case safecracker::CredentialMove::Failed:
        log_e("Wi-Fi password store: moving the old unencrypted copy failed");
        break;
    }
  }

  bool load(char* ssid, char* passphrase) override {
    return active_->load(ssid, passphrase);
  }
  safecracker::Status save(const char* ssid, const char* passphrase) override {
    return active_->save(ssid, passphrase);
  }
  safecracker::Status erase() override { return active_->erase(); }

 private:
  NvsCredentials plain_;
  EncryptedNvsCredentials encrypted_;
  safecracker::CredentialStore* active_ = &plain_;
};

// The robot's host name: stored in non-volatile storage, in a namespace of
// its own, and announced by Espressif's mDNS component.
class HostNames : public safecracker::HostNameStore,
                  public safecracker::NameResponder {
 public:
  bool begin() { return prefs_.begin("net", false); }
  bool load(char* name) override {
    name[0] = '\0';
    if (!prefs_.isKey("host")) {
      return false;
    }
    (void)prefs_.getString("host", name, safecracker::kHostNameMax + 1);
    return name[0] != '\0';
  }
  safecracker::Status save(const char* name) override {
    return prefs_.putString("host", name) == strlen(name)
               ? safecracker::Status::Ok
               : safecracker::Status::IoError;
  }
  // The host name and the DNS-SD instance name are the same text, as in
  // RepRapFirmware, where one machine name serves both (M550). The name the
  // robot gives its DHCP server follows at the next join.
  safecracker::Status setHostName(const char* name) override {
    setDhcpHostName(name);
    if (!started_) {
      return safecracker::Status::Ok;  // startDiscovery() announces it
    }
    const bool ok = mdns_hostname_set(name) == ESP_OK &&
                    mdns_instance_name_set(name) == ESP_OK;
    return ok ? safecracker::Status::Ok : safecracker::Status::IoError;
  }
  bool takeRenamed(char* name) override {
    bool taken = false;
    portENTER_CRITICAL(&lock_);
    if (renamedSet_) {
      (void)memcpy(name, renamed_, sizeof(renamed_));
      renamedSet_ = false;
      taken = true;
    }
    portEXIT_CRITICAL(&lock_);
    return taken;
  }
  // After MDNS.begin(): the component then tells this object each new host
  // name, also one it chose itself after a conflict ("Register a callback
  // notified when the hostname changes", mdns.h).
  void watch() {
    started_ = true;
    (void)mdns_register_hostname_changed_callback(&HostNames::onChanged, this);
  }

 private:
  // "Called from the mDNS service task ... Do not call mDNS APIs from this
  // callback" (mdns.h). It only copies the name; HostName::tick() takes it
  // from the loop.
  static void onChanged(const char* hostname, void* arg) {
    auto* self = static_cast<HostNames*>(arg);
    portENTER_CRITICAL(&self->lock_);
    (void)snprintf(self->renamed_, sizeof(self->renamed_), "%s", hostname);
    self->renamedSet_ = true;
    portEXIT_CRITICAL(&self->lock_);
  }

  Preferences prefs_;
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  char renamed_[safecracker::kHostNameMax + 1] = {};
  bool renamedSet_ = false;
  bool started_ = false;
};

// The USB serial port: JSON Lines and Improv packets, both ways.
class UsbPort : public safecracker::HostLink, public safecracker::ByteSink {
 public:
  void writeLine(const char* line, size_t len) override {
    Serial.write(reinterpret_cast<const uint8_t*>(line), len);
    Serial.write('\n');
  }
  void writeBytes(const uint8_t* data, size_t len) override {
    Serial.write(data, len);
  }
  // Passes what has arrived to the Wi-Fi setup service or the line reader,
  // at most kBytesPerCall bytes a call.
  void service(safecracker::ImprovSerial& improv, MachineCalls& machine,
               size_t link) {
    for (int i = 0; i < kBytesPerCall && Serial.available() > 0; ++i) {
      const uint8_t byte = static_cast<uint8_t>(Serial.read());
      if (improv.feed(byte, reader_.atLineStart())) {
        continue;
      }
      if (reader_.feed(byte)) {
        machine.handleLine(reader_.line(), reader_.length(), link);
      }
    }
  }

 private:
  static constexpr int kBytesPerCall = 512;
  safecracker::LineReader reader_;
};

// One TCP client. A line and its newline go out in one write, because the
// socket has TCP_NODELAY set and would send them as two packets.
class TcpClientLink : public safecracker::HostLink {
 public:
  void writeLine(const char* line, size_t len) override {
    if (!client.connected() || len > safecracker::kMaxLine) {
      return;  // no host: live lines are dropped
    }
    uint8_t out[safecracker::kMaxLine + 1];
    memcpy(out, line, len);
    out[len] = '\n';
    if (client.write(out, len + 1) != len + 1) {
      client.stop();
      lost.fetch_add(1);
    }
  }
  NetworkClient client;
  // Connections the robot lost: a write failed or the host went away.
  std::atomic<uint32_t> lost{0};
  safecracker::LineReader reader;
  size_t link = 0;
};

// The protocol's TCP server: "the robot is a TCP server, the host is the
// client". TCP_NODELAY is set, as ESPHome's API server sets it for state
// messages (api_connection.cpp), so a reply is not held back for the next
// one.
class TcpServer {
 public:
  TcpServer() : server_(safecracker::kDefaultTcpPort, kTcpClients) {}

  // `add` puts one link behind the queue of lines for the host and returns
  // its number (OutboundLines::add).
  template <class Add>
  void addTo(Add&& add) {
    for (TcpClientLink& c : clients_) {
      c.link = add(c);
    }
  }
  // Opens the listening socket. Called again after Wi-Fi comes back: "the
  // application callback can choose to close all sockets and re-create
  // them" (ESP-IDF Wi-Fi guide).
  void restart() {
    for (TcpClientLink& c : clients_) {
      c.client.stop();
      c.reader.reset();
    }
    server_.end();
    server_.begin();
    server_.setNoDelay(true);
  }
  void service(MachineCalls& machine, const safecracker::LinkSwitch& links) {
    if (!server_) {
      return;  // not listening yet: Wi-Fi has not come up
    }
    if (server_.hasClient()) {
      TcpClientLink& slot = freeSlot(links);
      slot.client.stop();
      slot.reader.reset();
      slot.client = server_.accept();
    }
    for (TcpClientLink& c : clients_) {
      if (c.client && !c.client.connected()) {
        c.client.stop();  // the host went away: free the socket
        c.lost.fetch_add(1);
      }
      for (int i = 0; i < kBytesPerCall && c.client.available() > 0; ++i) {
        if (c.reader.feed(static_cast<uint8_t>(c.client.read()))) {
          machine.handleLine(c.reader.line(), c.reader.length(), c.link);
        }
      }
    }
  }
  // Connections lost since start-up, for the health record. A connection
  // the robot closes itself, for a newer one or to open the socket again,
  // is not counted.
  uint32_t lost() const {
    uint32_t n = 0;
    for (const TcpClientLink& c : clients_) {
      n += c.lost.load();
    }
    return n;
  }

 private:
  // A slot with no client, or else one that is not the active link.
  TcpClientLink& freeSlot(const safecracker::LinkSwitch& links) {
    for (TcpClientLink& c : clients_) {
      if (!c.client.connected()) {
        return c;
      }
    }
    for (TcpClientLink& c : clients_) {
      if (c.link != links.active()) {
        return c;
      }
    }
    return clients_[0];
  }

  static constexpr int kBytesPerCall = 512;
  NetworkServer server_;
  TcpClientLink clients_[kTcpClients];
};

// Service discovery: the mDNS host name and the DNS-SD service
// "_safecracker._tcp" with its TXT record (RFC 6762, RFC 6763).
//
// The TXT record carries what a host wants to know before it connects:
// the protocol version, the firmware version, the fingerprint of the update
// key (absent when the firmware has none) and the result of the last
// update. tools/update_robot.py reads them, so that an update never takes
// the protocol link away from the dashboard.
//
// RFC 6763, 6.7 asks for "txtvers" as the first pair of the record.
// Espressif's mDNS component puts each new pair in front of the earlier
// ones (mdns_responder.c: "new_txt->next = srv->txt"), so it is added last.
inline bool discoveryStarted = false;

// The result of the last update changes once after a start-up, when a new
// image confirms itself. mdns_service_txt_item_set() replaces the value of
// a key that is already in the record ("Set/Add TXT item", mdns.h).
inline void setDiscoveryUpdate(const char* result) {
  if (discoveryStarted) {
    MDNS.addServiceTxt(kServiceName, "tcp", "update", result);
  }
}

inline bool startDiscovery(const char* hostName, const char* fwVersion,
                           const char* keyId, const char* updateResult) {
  static char proto[8];
  (void)snprintf(proto, sizeof(proto), "%d", safecracker::kProtocolVersion);
  if (!MDNS.begin(hostName)) {
    return false;
  }
  MDNS.setInstanceName(hostName);
  if (!MDNS.addService(kServiceName, "tcp", safecracker::kDefaultTcpPort)) {
    return false;
  }
  MDNS.addServiceTxt(kServiceName, "tcp", "update", updateResult);
  if (keyId != nullptr) {
    MDNS.addServiceTxt(kServiceName, "tcp", "key", keyId);
  }
  MDNS.addServiceTxt(kServiceName, "tcp", "proto", proto);
  MDNS.addServiceTxt(kServiceName, "tcp", "fw", fwVersion);
  MDNS.addServiceTxt(kServiceName, "tcp", "txtvers", "1");
  discoveryStarted = true;
  return true;
}

// Follows the Wi-Fi connection: reports it to the Machine and reopens the
// server socket each time the connection comes back. The Machine is told
// only of a change, so that this task does not call across to the Procedure
// task on every pass.
class NetworkWatch {
 public:
  void service(EspWifi& wifi, TcpServer& tcp, MachineCalls& machine,
               const char* hostName) {
    safecracker::NetworkInfo info{false, "", hostName,
                                  safecracker::kDefaultTcpPort};
    info.online = wifi.address(info.ip, sizeof(info.ip));
    if (info.online && !wasOnline_) {
      tcp.restart();
    }
    wasOnline_ = info.online;
    if (told_ && info.online == toldOnline_ && strcmp(info.ip, toldIp_) == 0 &&
        strcmp(hostName, toldHost_) == 0) {
      return;
    }
    machine.onNetwork(info);
    told_ = true;
    toldOnline_ = info.online;
    (void)snprintf(toldIp_, sizeof(toldIp_), "%s", info.ip);
    (void)snprintf(toldHost_, sizeof(toldHost_), "%s", hostName);
  }

 private:
  bool wasOnline_ = false;
  bool told_ = false;
  bool toldOnline_ = false;
  char toldIp_[sizeof(safecracker::NetworkInfo::ip)] = {};
  char toldHost_[safecracker::kHostNameMax + 1] = {};
};

}  // namespace target
