#include "NeoPixelRMT.h"
#include "esp_log.h"

static const char *TAG = "NeoPixelRMT";

NeoPixelRMT::NeoPixelRMT(uint16_t numPixels, gpio_num_t pin) :
    numPixels(numPixels), pin(pin), channel(RMT_CHANNEL_0),
    pixels(numPixels, 0),
    grb(numPixels * 3, 0)
{}

NeoPixelRMT::~NeoPixelRMT() {
    rmt_driver_uninstall(channel);
}

void NeoPixelRMT::begin() {
    setRMTConfig();
    ESP_ERROR_CHECK(rmt_translator_init(channel, sampleToRmt));
}

void NeoPixelRMT::setRMTConfig() {
    rmt_config_t config = {};
    config.rmt_mode = RMT_MODE_TX;
    config.channel = channel;
    config.gpio_num = pin;
    config.mem_block_num = 8; // all RMT blocks (only ch0 used): max tolerance to ISR refill latency on long frames
    config.clk_div = 2;  // 80MHz / 2 = 40MHz (25ns per tick)
    config.tx_config.loop_en = false;
    config.tx_config.carrier_en = false;
    config.tx_config.idle_output_en = true;
    config.tx_config.idle_level = RMT_IDLE_LEVEL_LOW;

    ESP_ERROR_CHECK(rmt_config(&config));
    ESP_ERROR_CHECK(rmt_driver_install(channel, 0, 0));
}

void NeoPixelRMT::setPixelColor(uint16_t idx, uint32_t color) {
    if (idx >= numPixels) return;

    // Convert RGB to GRB order for WS2812 LEDs
    uint8_t r = (color >> 16) & 0xFF;
    uint8_t g = (color >> 8) & 0xFF;
    uint8_t b = color & 0xFF;

    pixels[idx] = ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;
}

void NeoPixelRMT::fill(uint32_t color, int startIndex, int count) {
    if (startIndex < 0 || startIndex >= numPixels) return;
    if (count <= 0) return;

    int endIndex = startIndex + count;
    if (endIndex > numPixels) endIndex = numPixels;

    uint8_t r = (color >> 16) & 0xFF;
    uint8_t g = (color >> 8) & 0xFF;
    uint8_t b = color & 0xFF;
    uint32_t grbColor = ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;

    for (int i = startIndex; i < endIndex; i++) {
        pixels[i] = grbColor;
    }
}


void NeoPixelRMT::clear() {
    std::fill(pixels.begin(), pixels.end(), 0);
}

uint32_t NeoPixelRMT::Color(uint8_t r, uint8_t g, uint8_t b, uint8_t brightness) {
    if (brightness == 255) {
        return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }

    uint32_t r_scaled = (r * brightness) / 255;
    uint32_t g_scaled = (g * brightness) / 255;
    uint32_t b_scaled = (b * brightness) / 255;

    return (r_scaled << 16) | (g_scaled << 8) | b_scaled;
}

void IRAM_ATTR NeoPixelRMT::sampleToRmt(const void *src, rmt_item32_t *dest,
                                        size_t src_size, size_t wanted_num,
                                        size_t *translated_size,
                                        size_t *item_num) {
    if (src == nullptr || dest == nullptr) {
        *translated_size = 0;
        *item_num = 0;
        return;
    }
    // Bit waveforms built from constexpr ticks (compile-time immediates, no
    // flash-resident data access -- this runs in ISR context).
    rmt_item32_t bit0;
    bit0.duration0 = T0H; bit0.level0 = 1; bit0.duration1 = T0L; bit0.level1 = 0;
    rmt_item32_t bit1;
    bit1.duration0 = T1H; bit1.level0 = 1; bit1.duration1 = T1L; bit1.level1 = 0;

    size_t size = 0;
    size_t num = 0;
    const uint8_t *psrc = static_cast<const uint8_t *>(src);
    rmt_item32_t *pdest = dest;
    while (size < src_size && num + 8 <= wanted_num) {
        for (int bit = 7; bit >= 0; bit--) {
            *pdest++ = (*psrc & (1 << bit)) ? bit1 : bit0;
        }
        num += 8;
        size++;
        psrc++;
    }
    *translated_size = size;
    *item_num = num;
}

void NeoPixelRMT::show() {
    // Repack packed-GRB words into the byte stream the translator consumes.
    for (uint16_t i = 0; i < numPixels; i++) {
        uint32_t color = pixels[i];
        grb[i * 3 + 0] = (color >> 16) & 0xFF; // G
        grb[i * 3 + 1] = (color >> 8) & 0xFF;  // R
        grb[i * 3 + 2] = color & 0xFF;         // B
    }
    gpio_set_level(pin, 0);
    ets_delay_us(80); // 80us reset pulse
    ESP_ERROR_CHECK(rmt_write_sample(channel, grb.data(), grb.size(), true));
    ESP_ERROR_CHECK(rmt_wait_tx_done(channel, pdMS_TO_TICKS(100)));
}
