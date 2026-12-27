// Wi-Fi クライアントとして JSON メッセージを TCP サーバーに送信する例。
// 送信内容は「1 行 JSON」の TCP ストリームで、MQTT プロトコルではない。MQTT ブローカーへ
// 転送するには PubSubClient 等で CONNECT/PUBLISH を実装する必要がある（ポート 1883 に
// 生 JSON を送ってもブローカーは切断する）。HTTP エンドポイントへは別途 POST 実装が必要。
// WAN など信頼できない経路へ転送する場合は WiFiClientSecure（TLS）を使うこと。
//
// 必要な設定:
//   - WIFI_SSID: Wi-Fiネットワーク名
//   - WIFI_PASS: Wi-Fiパスワード
//   - SERVER_HOST: 送信先サーバーアドレス
//   - SERVER_PORT: 送信先ポート番号
//
// 配線 (ESP32-C3 DevKitM-1):
//   GNSS TX → GPIO4 (Serial1 RX)
//   GNSS RX → GPIO5 (Serial1 TX)
//   GND     → GND
// C6 も GPIO4/5、classic ESP32 は GPIO16/17。S3/WROVER 等は配線に合わせて変更する。
//
// Wi-Fi 接続や TCP 接続・Serial 出力の待機で UART 受信が溢れないよう、loop() は Serial1 の
// 読み取り・デコード・送信待ちキューへの投入に専念し、Serial への JSON エコーと
// ネットワーク接続・送信は別タスクで行う。タスク生成に失敗した場合は TCP 送信は行わず、
// loop() 内で同期的に Serial へエコーする（キューは不使用、超過時は件数のみ数える）。
// 切断中は送信待ちキュー（kTxQueueSize = 4 件）に保持し、再接続後に順次送信する。
// キュー満杯時は、先にスクラッチバッファへシリアライズし、収まった場合のみ最古の
// 未送信通報を破棄して最新を残す（バッファ超過時は既存キューを壊さず件数のみ数える）。
// pending が存在する間は、送信中・再送待ちの 1 件（pending）が破棄対象外で再試行上限も
// ないため、実効容量は pending 1 件 + 待ち 3 件となり、満杯時に捨てられるのは 2 番目に
// 古い通報からである。特定の通報で必ず切断するサーバーでは pending が滞留し、後続も送れない。
// 0 バイト送信失敗（RetryableFail）は該当メッセージを保持し再接続後に全文を再送する。
// 1 バイト以上送信済みで失敗した場合（PartialFail）も切断して全文を再送し、件数を数える。
// 改行は最後に送るため、受信側は切断時に改行の無い行を破棄すること。半開き接続で
// 書き込みがバッファに入ったまま未達になった場合は検出できず、再送もされない。
// Serial エコーは TX とは独立したエコーキュー（kEchoQueueSize = 4 件）経由で echoTask が
// ネットワーク接続待ちの影響を受けずに出力する（満杯時はエコーのみ破棄し件数を数える）。
// 受信側で遅延到着が問題になる場合はタイムスタンプ等で判定すること。

#if !defined(ESP32)
#error "wifi_client uses the ESP32 Arduino core (WiFi.h / Serial1 / FreeRTOS)."
#endif

#include <atomic>
#include <cstring>
#include <azaraC.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#ifndef WIFI_SSID
  #define WIFI_SSID "YOUR_SSID"
#endif
#ifndef WIFI_PASS
  #define WIFI_PASS "YOUR_PASS"
#endif
#ifndef SERVER_HOST
  #define SERVER_HOST "192.168.1.100"
#endif
#ifndef SERVER_PORT
  #define SERVER_PORT 1883   // 送信先 TCP ポート（1883 は MQTT の慣習だが本例は生 JSON 行を送る）
#endif

// UART 受信バッファ（既定の 256 B ではタスク切替や瞬間的な遅延で溢れやすいため拡張する）
static constexpr size_t   kUartRxBufferSize    = 2048;
static constexpr size_t   kTxQueueSize         = 4;
static constexpr size_t   kEchoQueueSize       = kTxQueueSize;
// 63 ページ集約（最大 1,134 B 本文）の全バイトが \u00XX（6 B）にエスケープされても
// 6,804 B となり、JSON キー・メタデータ（数百〜千 B 程度）を加えても収まるよう 8192 B を確保する。
// ESP32 では静的確保（TX 4 + scratch 1 + echo 4 = 9 × 8,192 B = 72 KB）のため、
// loop() でのヒープ確保・断片化も避けられる。
static constexpr size_t   kJsonBufSize         = 8192;
static constexpr uint32_t kNetTaskStackSize    = 6144; // バイト単位（ESP32 FreeRTOS）
static constexpr uint32_t kEchoTaskStackSize   = 3072; // バイト単位
static constexpr uint32_t kReconnectIntervalMs = 5000;
static constexpr int32_t  kTcpConnectTimeoutMs = 3000;

azaraC::Parser  parser;
azaraC::Message msg;
WiFiClient      wifiClient;

static uint32_t cached_gnss_unix_time = 0;

// Serial 出力を JSON 行単位で排他する（networkTask のログが JSON 行に混ざるのを防ぐ）
static StaticSemaphore_t g_serialMutexBuffer;
static SemaphoreHandle_t g_serialMutex = nullptr;

// 静的確保した JSON 行バッファをインデックスキューで受け渡す（借用ポインタやヒープ確保を避ける）
struct TxSlot {
    char   buf[kJsonBufSize];
    size_t len = 0;
};

// Arduino の .ino プリプロセッサは最初の関数定義より前に自動プロトタイプを挿入するため、
// 関数戻り値に使う enum class はここで先に宣言しておく。
enum class SendResult { Ok, RetryableFail, PartialFail };

// networkTask の状態。自動プロトタイプより前に宣言する必要がある。
struct NetState {
    uint32_t lastWifiAttempt = 0;
    uint32_t lastTcpAttempt  = 0;
    bool     wifiStarted     = false;
    bool     tcpStarted      = false;
    bool     hasPending      = false;
    uint8_t  pendingSlotIdx  = 0;
};

static TxSlot          g_txSlots[kTxQueueSize];
static TxSlot          g_loopScratch;
static StaticQueue_t   g_freeQueueBuffer;
static StaticQueue_t   g_readyQueueBuffer;
static uint8_t         g_freeQueueStorage[kTxQueueSize];
static uint8_t         g_readyQueueStorage[kTxQueueSize];
static QueueHandle_t   g_freeQueue  = nullptr;
static QueueHandle_t   g_readyQueue = nullptr;

static TxSlot          g_echoSlots[kEchoQueueSize];
static StaticQueue_t   g_echoFreeQueueBuffer;
static StaticQueue_t   g_echoQueueBuffer;
static uint8_t         g_echoFreeQueueStorage[kEchoQueueSize];
static uint8_t         g_echoQueueStorage[kEchoQueueSize];
static QueueHandle_t   g_echoFreeQueue = nullptr;
static QueueHandle_t   g_echoQueue     = nullptr;

static bool g_netTaskStarted  = false;
static bool g_echoTaskStarted = false;

// エコータスクはスタックと TCB を静的確保し、FreeRTOS のヒープを消費しない
static StaticTask_t g_echoTaskBuffer;
static StackType_t  g_echoTaskStack[kEchoTaskStackSize];

// loop() が g_serialMutex でブロックされないよう、エラー件数はアトミックカウンタに積み、
// networkTask 側でまとめて Serial に出力する。
static std::atomic<uint32_t> g_droppedOldest{0};
static std::atomic<uint32_t> g_skippedTooLarge{0};
static std::atomic<uint32_t> g_droppedFull{0};
static std::atomic<uint32_t> g_echoDropped{0};
static std::atomic<uint32_t> g_resentPartial{0};

static void lockSerial() {
    if (g_serialMutex) xSemaphoreTake(g_serialMutex, portMAX_DELAY);
}

static void unlockSerial() {
    if (g_serialMutex) xSemaphoreGive(g_serialMutex);
}

static void logLine(const __FlashStringHelper* s) {
    lockSerial();
    Serial.println(s);
    unlockSerial();
}

static void logCounterIfNonZero(const __FlashStringHelper* prefix, std::atomic<uint32_t>& counter) {
    const uint32_t n = counter.exchange(0, std::memory_order_relaxed);
    if (n == 0) return;
    lockSerial();
    Serial.print(prefix);
    Serial.println(n);
    unlockSerial();
}

static void drainTxCounters() {
    logCounterIfNonZero(F("[tcp] dropped oldest (TX queue full): "), g_droppedOldest);
    logCounterIfNonZero(F("[tcp] skipped (JSON exceeds buffer): "), g_skippedTooLarge);
    logCounterIfNonZero(F("[tcp] dropped (TX queue full): "), g_droppedFull);
    logCounterIfNonZero(F("[tcp] partial write, resending: "), g_resentPartial);
    logCounterIfNonZero(F("[serial] echo dropped (echo queue full): "), g_echoDropped);
}

// ステータスLED制御（active low）。既定では ESP32C3 Dev Module（DevKitM-1 など、
// ARDUINO_ESP32C3_DEV）の内蔵 LED (GPIO8) を駆動する。GPIO8 は ESP32-C3 の strapping ピンで、
// 他の C3 ボードでは別の用途に使われていることがあるため、ボード非依存の
// CONFIG_IDF_TARGET_ESP32C3 では駆動しない。配線に合わせて WIFI_CLIENT_STATUS_LED_PIN を
// 整数のピン番号で定義すれば任意のボードで使える（-1 で無効）。
#ifndef WIFI_CLIENT_STATUS_LED_PIN
#  if defined(ARDUINO_ESP32C3_DEV)
#    define WIFI_CLIENT_STATUS_LED_PIN 8
#  else
#    define WIFI_CLIENT_STATUS_LED_PIN -1
#  endif
#endif

void setStatusLED(bool on) {
#if WIFI_CLIENT_STATUS_LED_PIN >= 0
    static bool initialized = false;
    if (!initialized) {
        pinMode(WIFI_CLIENT_STATUS_LED_PIN, OUTPUT);
        initialized = true;
    }
    digitalWrite(WIFI_CLIENT_STATUS_LED_PIN, on ? LOW : HIGH);
#else
    (void)on;
#endif
}

// Wi-Fi 接続（networkTask 内でのみ呼ぶため、待機中も loop() の UART 受信は止まらない）
static void connectWiFi(bool firstAttempt) {
    lockSerial();
    Serial.print(F("[wifi] connecting to "));
    Serial.println(WIFI_SSID);
    unlockSerial();

    if (firstAttempt) {
        WiFi.setAutoReconnect(true);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
    } else {
        WiFi.reconnect();
    }

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        attempts++;
    }

    lockSerial();
    if (WiFi.status() == WL_CONNECTED) {
        Serial.print(F("[wifi] connected, IP: "));
        Serial.println(WiFi.localIP());
    } else {
        Serial.println(F("[wifi] connection failed"));
    }
    unlockSerial();
}

// TCP サーバー接続（切断時のみ、networkTask 内でのみ呼ぶ）
static bool connectServer() {
    if (wifiClient.connected()) {
        return true;
    }

    lockSerial();
    Serial.print(F("[tcp] connecting to "));
    Serial.print(SERVER_HOST);
    Serial.print(F(":"));
    Serial.println(SERVER_PORT);
    unlockSerial();

    if (wifiClient.connect(SERVER_HOST, SERVER_PORT, kTcpConnectTimeoutMs)) {
        logLine(F("[tcp] connected"));
        return true;
    }

    wifiClient.stop();
    logLine(F("[tcp] connection failed"));
    return false;
}


static size_t writeAll(const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        if (!wifiClient.connected()) break;
        size_t n = wifiClient.write(data + sent, len - sent);
        if (n == 0) break;
        sent += n;
    }
    return sent;
}

static SendResult sendJsonLine(const TxSlot& slot) {
    if (!wifiClient.connected()) return SendResult::RetryableFail;
    static const uint8_t kNewline = '\n';
    size_t totalSent = writeAll(reinterpret_cast<const uint8_t*>(slot.buf), slot.len);
    if (totalSent == slot.len) {
        totalSent += writeAll(&kNewline, 1);
    }
    if (totalSent == 0) return SendResult::RetryableFail;
    if (totalSent < slot.len + 1) return SendResult::PartialFail;
    // 全バイト書き込み済みなら connected() を再確認せず Ok を返す（直後の切断で再送すると重複するため）。
    return SendResult::Ok;
}

static void printJsonLine(const TxSlot& slot) {
    lockSerial();
    Serial.write(reinterpret_cast<const uint8_t*>(slot.buf), slot.len);
    Serial.println();
    unlockSerial();
}

static void enqueueEcho(const char* buf, size_t len) {
    uint8_t echoIdx = 0;
    if (xQueueReceive(g_echoFreeQueue, &echoIdx, 0) != pdTRUE) {
        g_echoDropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    std::memcpy(g_echoSlots[echoIdx].buf, buf, len + 1);
    g_echoSlots[echoIdx].len = len;
    xQueueSend(g_echoQueue, &echoIdx, 0);
}

// 満杯検出後のスロット確保。シリアライズ中に返却された空き枠を優先し、無ければ最古を破棄する。
static bool acquireOverflowSlot(uint8_t& slotIdx) {
    if (xQueueReceive(g_freeQueue, &slotIdx, 0) == pdTRUE) return true;
    if (xQueueReceive(g_readyQueue, &slotIdx, 0) == pdTRUE) {
        g_droppedOldest.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    if (xQueueReceive(g_freeQueue, &slotIdx, 0) == pdTRUE) return true;
    g_droppedFull.fetch_add(1, std::memory_order_relaxed);
    return false;
}

static void handleDecodedMessage(const azaraC::Message& m, size_t maxJsonLen = kJsonBufSize) {
    const size_t cap = maxJsonLen < kJsonBufSize ? maxJsonLen : kJsonBufSize;

    // タスク未起動時はキューに触れず、同期的に Serial へエコーする
    if (!g_netTaskStarted) {
        size_t required = 0;
        size_t written = azaraC::toJson(m, g_loopScratch.buf, cap, &required);
        if (required == written) {
            g_loopScratch.len = written;
            printJsonLine(g_loopScratch);
        } else {
            g_skippedTooLarge.fetch_add(1, std::memory_order_relaxed);
        }
        drainTxCounters();
        return;
    }

    uint8_t slotIdx = 0;
    if (xQueueReceive(g_freeQueue, &slotIdx, 0) == pdTRUE) {
        // 空きがある場合は TX スロットへ直接シリアライズ（ゼロコピー TX）
        size_t required = 0;
        size_t written = azaraC::toJson(m, g_txSlots[slotIdx].buf, cap, &required);
        if (required == written) {
            g_txSlots[slotIdx].len = written;
            enqueueEcho(g_txSlots[slotIdx].buf, written);
            xQueueSend(g_readyQueue, &slotIdx, 0);
        } else {
            xQueueSend(g_freeQueue, &slotIdx, 0);
            g_skippedTooLarge.fetch_add(1, std::memory_order_relaxed);
        }
        return;
    }

    // 満杯時は先にスクラッチへシリアライズし、収まった場合のみ最古を破棄して最新を残す
    size_t required = 0;
    size_t written = azaraC::toJson(m, g_loopScratch.buf, cap, &required);
    if (required != written) {
        g_skippedTooLarge.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    if (!acquireOverflowSlot(slotIdx)) return;

    std::memcpy(g_txSlots[slotIdx].buf, g_loopScratch.buf, written + 1);
    g_txSlots[slotIdx].len = written;
    enqueueEcho(g_txSlots[slotIdx].buf, written);
    xQueueSend(g_readyQueue, &slotIdx, 0);
}

// 独立エコーキューから最大 maxItems 件を排出する。
// 連続入力時に TCP 接続・送信処理が飢餓状態にならないよう 1 周あたりの件数を制限する。
static size_t drainEchoQueue(size_t maxItems = kEchoQueueSize) {
    size_t drained = 0;
    uint8_t echoIdx = 0;
    while (drained < maxItems && xQueueReceive(g_echoQueue, &echoIdx, 0) == pdTRUE) {
        printJsonLine(g_echoSlots[echoIdx]);
        xQueueSend(g_echoFreeQueue, &echoIdx, portMAX_DELAY);
        ++drained;
    }
    return drained;
}

static void handleSendResult(SendResult res, uint8_t& pendingSlotIdx, bool& hasPending,
                             bool& tcpStarted, uint32_t& lastTcpAttempt) {
    switch (res) {
        case SendResult::Ok:
            logLine(F("[tcp] sent"));
            xQueueSend(g_freeQueue, &pendingSlotIdx, portMAX_DELAY);
            hasPending = false;
            break;
        case SendResult::RetryableFail:
            // 0 バイト失敗時は切断してバックオフ後に同じ通報を再送する
            wifiClient.stop();
            tcpStarted = true;
            lastTcpAttempt = millis();
            logLine(F("[tcp] send failed (will retry)"));
            break;
        case SendResult::PartialFail:
            // 改行は最後に送るため受信側は未完の行を破棄できる。切断して同じ通報を全文再送する
            wifiClient.stop();
            tcpStarted = true;
            lastTcpAttempt = millis();
            g_resentPartial.fetch_add(1, std::memory_order_relaxed);
            logLine(F("[tcp] partial write (will resend)"));
            break;
    }
}

// Serial エコー専用タスク。Wi-Fi/TCP の接続待ち（最大約 10 秒）の影響を受けない。
static void echoTaskStep(TickType_t waitTicks) {
    uint8_t echoIdx = 0;
    if (xQueueReceive(g_echoQueue, &echoIdx, waitTicks) == pdTRUE) {
        printJsonLine(g_echoSlots[echoIdx]);
        xQueueSend(g_echoFreeQueue, &echoIdx, portMAX_DELAY);
    }
}

static void echoTask(void* /*pvParameters*/) {
    for (;;) echoTaskStep(portMAX_DELAY);
}

// networkTask の 1 周分（テストから直接呼べるように分離）
static void networkTaskStep(NetState& st) {
    drainTxCounters();

    // エコータスクを生成できなかった場合のみ、ここで上限付きで排出する
    if (!g_echoTaskStarted) drainEchoQueue();

    const bool wifiConnected = (WiFi.status() == WL_CONNECTED);
    const bool tcpConnected  = wifiConnected && wifiClient.connected();

    if (!st.hasPending) {
        const TickType_t waitTicks = tcpConnected ? pdMS_TO_TICKS(50) : 0;
        if (xQueueReceive(g_readyQueue, &st.pendingSlotIdx, waitTicks) == pdTRUE) {
            st.hasPending = true;
        }
    }

    if (!wifiConnected) {
        setStatusLED(false);
        uint32_t now = millis();
        if (!st.wifiStarted || (now - st.lastWifiAttempt >= kReconnectIntervalMs)) {
            const bool firstAttempt = !st.wifiStarted;
            st.wifiStarted = true;
            connectWiFi(firstAttempt);
            // connectWiFi() は最大約10秒ブロックするため、完了時刻を基準に再接続間隔を空ける
            st.lastWifiAttempt = millis();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
        return;
    }

    setStatusLED(true);

    if (!wifiClient.connected()) {
        uint32_t now = millis();
        if (!st.tcpStarted || (now - st.lastTcpAttempt >= kReconnectIntervalMs)) {
            st.tcpStarted = true;
            connectServer();
            st.lastTcpAttempt = millis();
        }
        vTaskDelay(pdMS_TO_TICKS(50));
        return;
    }

    if (st.hasPending) {
        handleSendResult(sendJsonLine(g_txSlots[st.pendingSlotIdx]),
                         st.pendingSlotIdx, st.hasPending, st.tcpStarted, st.lastTcpAttempt);
    }
}

// Wi-Fi 接続・TCP 再接続・送信を担当するタスク。
// シングルコア（ESP32-C3 / C6）でも動作するようコア固定しない。
static void networkTask(void* /*pvParameters*/) {
    NetState st;
    for (;;) networkTaskStep(st);
}

void setup() {
    Serial.begin(115200);
    uint32_t start = millis();
    while (!Serial && (millis() - start < 5000)) { delay(10); } // 5秒タイムアウト

    g_serialMutex   = xSemaphoreCreateMutexStatic(&g_serialMutexBuffer);
    g_freeQueue     = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_freeQueueStorage, &g_freeQueueBuffer);
    g_readyQueue    = xQueueCreateStatic(kTxQueueSize, sizeof(uint8_t), g_readyQueueStorage, &g_readyQueueBuffer);
    g_echoFreeQueue = xQueueCreateStatic(kEchoQueueSize, sizeof(uint8_t), g_echoFreeQueueStorage, &g_echoFreeQueueBuffer);
    g_echoQueue     = xQueueCreateStatic(kEchoQueueSize, sizeof(uint8_t), g_echoQueueStorage, &g_echoQueueBuffer);
    for (uint8_t i = 0; i < kTxQueueSize; ++i) {
        xQueueSend(g_freeQueue, &i, 0);
    }
    for (uint8_t i = 0; i < kEchoQueueSize; ++i) {
        xQueueSend(g_echoFreeQueue, &i, 0);
    }

    logLine(F("[azaraC] wifi_client ready"));

    // begin() より前に受信バッファサイズを拡張する
    Serial1.setRxBufferSize(kUartRxBufferSize);
#if defined(ARDUINO_ESP32C3_DEV) || defined(CONFIG_IDF_TARGET_ESP32C3)
    Serial1.begin(9600, SERIAL_8N1, /*rx=*/4, /*tx=*/5);
#elif defined(CONFIG_IDF_TARGET_ESP32C6) || defined(ARDUINO_ESP32C6_DEV)
    // ESP32-C6 は GPIO16/17 が UART0（Serial 出力）なので別ピンを使う
    Serial1.begin(9600, SERIAL_8N1, /*rx=*/4, /*tx=*/5);
#elif defined(ESP32)
    // classic ESP32 は GPIO16/17 が UART2 の既定。S3 などは配線に合わせて変更する
    Serial1.begin(9600, SERIAL_8N1, /*rx=*/16, /*tx=*/17);
#else
    Serial1.begin(9600, SERIAL_8N1);
#endif

    // loop() より先にネットワーク接続を開始しないことで、起動直後から UART を読み続けられる
    // エコータスクを先に生成し、networkTask 開始時点で g_echoTaskStarted を確定させる
    TaskHandle_t echoHandle =
        xTaskCreateStatic(echoTask, "azaraC_echo", kEchoTaskStackSize, nullptr, 1,
                          g_echoTaskStack, &g_echoTaskBuffer);
    g_echoTaskStarted = (echoHandle != nullptr);
    if (!g_echoTaskStarted) logLine(F("[serial] echo task creation failed"));
    BaseType_t rc = xTaskCreate(networkTask, "azaraC_net", kNetTaskStackSize, nullptr, 1, nullptr);
    g_netTaskStarted = (rc == pdPASS);
    if (!g_netTaskStarted) {
        if (echoHandle != nullptr) {
            vTaskDelete(echoHandle);
            g_echoTaskStarted = false;
        }
        setStatusLED(false);
        logLine(F("[net] task creation failed"));
    }
}

void loop() {
    parser.updateClock();  // 無受信期間でも 32 bit 時刻の折り返しを観測する

    bool readAny = false;
    while (Serial1.available()) {
        readAny = true;
        uint8_t b = static_cast<uint8_t>(Serial1.read());

        // 第3引数に UNIX 時刻を渡すと DCR/DCX 電文の「年」が解決する
        if (parser.feed(b, msg, cached_gnss_unix_time)) {
            handleDecodedMessage(msg);
        }
    }

    if (!readAny) {
        delay(1);
    }
}
