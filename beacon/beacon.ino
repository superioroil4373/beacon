/*
 * Beacon: live music, streamed from where it happens (work in progress)
 *
 * Hardware: ESP32-S3 with PSRAM, PCM1808 I2S audio ADC (line in),
 *           a push button to go live and a status LED
 * Stream:   48 kHz stereo audio, converted to 16-bit PCM, buffered in PSRAM
 *           and sent over a TCP connection to a relay server, which feeds
 *           the web radio portal.
 *
 * All credentials live in secrets.h (git-ignored). See secrets.example.h.
 */

#include <WiFi.h>
#include "driver/i2s.h" // legacy I2S driver (ESP32 Arduino core 2.x)
#include "secrets.h"

// --- PINS ---
const int BUTTON_PIN = 4;   // Push button (to GND with internal pull-up)
const int LED_PIN = 2;      // Status LED

// I2S configuration for the PCM1808 (the ESP32 is the clock master)
#define I2S_NUM         I2S_NUM_0
#define I2S_SAMPLE_RATE 48000
#define I2S_BITS_PER_SAMPLE I2S_BITS_PER_SAMPLE_32BIT // PCM1808 sends 24-bit audio in 32-bit slots
#define I2S_CHANNEL_FMT I2S_CHANNEL_FMT_RIGHT_LEFT

// I2S pin mapping for the ESP32-S3
#define I2S_MCK_IO      (GPIO_NUM_38) // Master clock (MCLK): the PCM1808 needs it
#define I2S_SCK_IO      (GPIO_NUM_42) // BCLK / bit clock
#define I2S_WS_IO       (GPIO_NUM_41) // LRCK / word select
#define I2S_DI_IO       (GPIO_NUM_40) // Data in (from the PCM1808's DOUT)

// --- PSRAM RING BUFFER ---
#define BUFFER_SIZE     (512 * 1024) // 512 KB ring buffer (~2.7 seconds of audio)
uint8_t* psram_buffer = NULL;
volatile size_t head = 0;
volatile size_t tail = 0;
volatile bool is_streaming = false;

WiFiClient client;
TaskHandle_t audioTaskHandle = NULL;
TaskHandle_t netTaskHandle = NULL;

// --- AUDIO CAPTURE TASK (Core 1) ---
void audioTask(void *pvParameters) {
    size_t bytes_read = 0;
    // 32-bit stereo samples from I2S
    int32_t i2s_raw_buffer[512];
    // The same samples converted to 16-bit PCM
    int16_t pcm_16_buffer[512];

    while (true) {
        if (is_streaming) {
            // Read raw data from the I2S DMA
            i2s_read(I2S_NUM, (void*)i2s_raw_buffer, sizeof(i2s_raw_buffer), &bytes_read, portMAX_DELAY);
            int samples_read = bytes_read / sizeof(int32_t);

            for (int i = 0; i < samples_read; i++) {
                // Keep the top 16 bits of each 32-bit slot (s16le)
                int32_t sample = i2s_raw_buffer[i] >> 16;
                if (sample > 32767) sample = 32767;
                if (sample < -32768) sample = -32768;
                pcm_16_buffer[i] = (int16_t)sample;
            }

            size_t bytes_to_write = samples_read * sizeof(int16_t);

            // Write the PCM into the PSRAM ring buffer, wrapping at the end.
            // If the network falls behind and the buffer is full, this chunk
            // is dropped rather than overwriting audio not yet sent.
            vTaskSuspendAll(); // Protect pointer updates
            size_t used = (head >= tail) ? (head - tail) : (BUFFER_SIZE - tail + head);
            size_t free_space = BUFFER_SIZE - used - 1;
            if (bytes_to_write <= free_space) {
                size_t first = BUFFER_SIZE - head;
                if (first > bytes_to_write) first = bytes_to_write;
                memcpy(psram_buffer + head, pcm_16_buffer, first);
                memcpy(psram_buffer, (uint8_t*)pcm_16_buffer + first, bytes_to_write - first);
                head = (head + bytes_to_write) % BUFFER_SIZE;
            }
            xTaskResumeAll();
        } else {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
}

// --- NETWORK STREAMING TASK (Core 0) ---
void netTask(void *pvParameters) {
    while (true) {
        if (is_streaming) {
            if (!client.connected()) {
                Serial.println("Connecting to relay server...");
                digitalWrite(LED_PIN, LOW); // LED off while connecting
                if (client.connect(RELAY_HOST, RELAY_PORT)) {
                    Serial.println("Connected to relay server!");

                    // Open the stream: the relay only accepts this secret path
                    client.print("POST " STREAM_PATH " HTTP/1.1\r\n");
                    client.print("Host: " RELAY_HOST "\r\n");
                    client.print("Content-Type: application/octet-stream\r\n");
                    client.print("Connection: keep-alive\r\n");
                    client.print("\r\n"); // Empty line ends the headers

                    digitalWrite(LED_PIN, HIGH); // Solid LED = live
                } else {
                    Serial.println("Connection failed, retrying in 2s...");
                    vTaskDelay(pdMS_TO_TICKS(2000));
                    continue;
                }
            }

            // Read from the PSRAM ring buffer and push to the TCP socket
            vTaskSuspendAll();
            size_t current_head = head;
            size_t current_tail = tail;
            xTaskResumeAll();

            if (current_head != current_tail) {
                size_t available_bytes = (current_head >= current_tail) ?
                                         (current_head - current_tail) :
                                         (BUFFER_SIZE - current_tail + current_head);

                if (available_bytes > 0) {
                    size_t chunk = (available_bytes > 1024) ? 1024 : available_bytes;

                    if (current_tail + chunk > BUFFER_SIZE) {
                        chunk = BUFFER_SIZE - current_tail;
                    }

                    size_t written = client.write(psram_buffer + current_tail, chunk);

                    vTaskSuspendAll();
                    tail = (tail + written) % BUFFER_SIZE;
                    xTaskResumeAll();
                }
            } else {
                vTaskDelay(pdMS_TO_TICKS(5)); // Yield briefly if the buffer is empty
            }
        } else {
            if (client.connected()) {
                client.stop();
                Serial.println("Disconnected from relay server.");
            }
            digitalWrite(LED_PIN, LOW);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

void setup() {
    Serial.begin(115200);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);

    if (psramInit()) {
        Serial.println("PSRAM initialized successfully!");
        psram_buffer = (uint8_t*) ps_malloc(BUFFER_SIZE);
    }
    if (psram_buffer == NULL) {
        Serial.println("ERROR: PSRAM not available! Check board settings.");
        while (1) delay(1000); // Halt, but keep yielding so the watchdog stays happy
    }

    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.print("Connecting to WiFi");
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\nWiFi connected!");

    i2s_config_t i2s_config = {
        .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
        .sample_rate = I2S_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE,
        .channel_format = I2S_CHANNEL_FMT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = true, // Accurate audio clocks
        .tx_desc_auto_clear = false,
        .fixed_mclk = 0
    };

    i2s_pin_config_t pin_config = {
        .mck_io_num = I2S_MCK_IO, // first, to match the struct's field order
        .bck_io_num = I2S_SCK_IO,
        .ws_io_num = I2S_WS_IO,
        .data_out_num = I2S_PIN_NO_CHANGE,
        .data_in_num = I2S_DI_IO
    };

    i2s_driver_install(I2S_NUM, &i2s_config, 0, NULL);
    i2s_set_pin(I2S_NUM, &pin_config);
    i2s_zero_dma_buffer(I2S_NUM);

    xTaskCreatePinnedToCore(audioTask, "AudioTask", 4096, NULL, 2, &audioTaskHandle, 1);
    xTaskCreatePinnedToCore(netTask, "NetTask", 4096, NULL, 1, &netTaskHandle, 0);
}

void loop() {
    // The button toggles between live and idle
    static bool last_button_state = HIGH;
    bool current_button_state = digitalRead(BUTTON_PIN);

    if (last_button_state == HIGH && current_button_state == LOW) {
        is_streaming = !is_streaming;
        Serial.printf("Stream state changed: %s\n", is_streaming ? "LIVE" : "IDLE");
        delay(300);
    }
    last_button_state = current_button_state;

    delay(10);
}
