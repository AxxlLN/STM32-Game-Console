#include "drivers/audio.h"
#include "board.h"
#include "diagnostic_logic.h"

#define HALF_SAMPLES 128U
#define SAMPLE_TARGET 22050U
#define MIDPOINT 2048U
#define MAX_AMPLITUDE 480U

_Static_assert((HALF_SAMPLES * sizeof(uint16_t)) % 32U == 0,
               "Each DMA half must occupy whole 32-byte lines");

static DAC_HandleTypeDef dac = { .Instance = DAC1 };
static DMA_HandleTypeDef dma = { .Instance = DMA1_Stream0 };
static TIM_HandleTypeDef timer = { .Instance = TIM6 };
__attribute__((section(".dma"), aligned(32)))
static uint16_t samples[2U * HALF_SAMPLES];

const char *const audio_names[TONE_COUNT] = { "SINE 440 HZ", "SINE 880 HZ", "MELODY", "SILENCE" };
uint32_t audio_sample_rate;
volatile uint32_t audio_error;
unsigned audio_volume = 25U, audio_frequency;
bool audio_playing;
static bool ready;
static uint32_t phase, note_end;
static volatile uint32_t step;
static volatile unsigned target;
static unsigned amplitude, current_tone, note;
static bool dirty_half[2];
static const uint16_t melody[] = { 440, 0, 554, 0, 659, 0, 880 };

static void set_frequency(unsigned hz)
{
    uint32_t phase_step = (uint32_t)(((uint64_t)hz << 32U) / audio_sample_rate);
    uint32_t saved_mask = __get_PRIMASK();
    __disable_irq();
    step = phase_step;
    target = hz ? MAX_AMPLITUDE * audio_volume / 100U : 0U;
    __set_PRIMASK(saved_mask);
    audio_frequency = hz;
}

static void render(unsigned offset)
{
    static const int16_t sine[64] = {
        0, 100, 200, 297, 392, 483, 569, 650,
        724, 792, 851, 903, 946, 980, 1004, 1019,
        1024, 1019, 1004, 980, 946, 903, 851, 792,
        724, 650, 569, 483, 392, 297, 200, 100,
        0, -100, -200, -297, -392, -483, -569, -650,
        -724, -792, -851, -903, -946, -980, -1004, -1019,
        -1024, -1019, -1004, -980, -946, -903, -851, -792,
        -724, -650, -569, -483, -392, -297, -200, -100,
    };
    unsigned goal = target;
    uint32_t increment = step;
    unsigned half = offset / HALF_SAMPLES;
    if (!goal && !amplitude && !dirty_half[half]) return;
    dirty_half[half] = goal || amplitude;
    for (unsigned i = offset; i < offset + HALF_SAMPLES; ++i) {
        if (amplitude < goal) ++amplitude;
        else if (amplitude > goal) --amplitude;
        samples[i] = (uint16_t)((int)MIDPOINT + sine[phase >> 26U] * (int)amplitude / 1024);
        phase += increment;
    }
    __DMB();
}

bool audio_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DAC12_CLK_ENABLE();
    __HAL_RCC_TIM6_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    GPIO_InitTypeDef gpio = { .Pin = GPIO_PIN_4, .Mode = GPIO_MODE_ANALOG };
    HAL_GPIO_Init(GPIOA, &gpio);

    dma.Init = (DMA_InitTypeDef) {
        .Request = DMA_REQUEST_DAC1_CH1, .Direction = DMA_MEMORY_TO_PERIPH,
        .PeriphInc = DMA_PINC_DISABLE, .MemInc = DMA_MINC_ENABLE,
        .PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD, .MemDataAlignment = DMA_MDATAALIGN_HALFWORD,
        .Mode = DMA_CIRCULAR, .Priority = DMA_PRIORITY_HIGH, .FIFOMode = DMA_FIFOMODE_DISABLE,
    };
    DAC_ChannelConfTypeDef channel = {
        .DAC_Trigger = DAC_TRIGGER_T6_TRGO, .DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE,
        .DAC_ConnectOnChipPeripheral = DAC_CHIPCONNECT_EXTERNAL,
        .DAC_UserTrimming = DAC_TRIMMING_FACTORY,
    };
    uint32_t kernel = board_apb1_timer_hz();
    uint32_t period = (kernel + SAMPLE_TARGET / 2U) / SAMPLE_TARGET;
    timer.Init = (TIM_Base_InitTypeDef) { .Period = period - 1U };
    TIM_MasterConfigTypeDef trigger = { .MasterOutputTrigger = TIM_TRGO_UPDATE };
    audio_error = 0x401U;
    if (!period || period > 65536U || HAL_DMA_Init(&dma) != HAL_OK ||
        HAL_DAC_Init(&dac) != HAL_OK || HAL_DAC_ConfigChannel(&dac, &channel, DAC_CHANNEL_1) != HAL_OK ||
        HAL_TIM_Base_Init(&timer) != HAL_OK ||
        HAL_TIMEx_MasterConfigSynchronization(&timer, &trigger) != HAL_OK) return false;

    __HAL_LINKDMA(&dac, DMA_Handle1, dma);
    for (unsigned i = 0; i < 2U * HALF_SAMPLES; ++i) samples[i] = MIDPOINT;
    audio_sample_rate = kernel / period;
    HAL_DAC_SetValue(&dac, DAC_CHANNEL_1, DAC_ALIGN_12B_R, MIDPOINT);
    HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 1, 0);
    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
    /* Publish the initial samples before enabling the DMA stream. */
    __DMB();
    if (HAL_DAC_Start_DMA(&dac, DAC_CHANNEL_1, (const uint32_t *)samples,
                          2U * HALF_SAMPLES, DAC_ALIGN_12B_R) != HAL_OK) return false;
    audio_error = 0;
    ready = HAL_TIM_Base_Start(&timer) == HAL_OK;
    if (!ready) {
        HAL_DAC_Stop_DMA(&dac, DAC_CHANNEL_1);
        audio_error = 0x401U;
    }
    return ready;
}

void audio_start(unsigned tone, uint32_t now)
{
    if (!ready) return;
    current_tone = tone;
    note = 0;
    audio_playing = true;
    unsigned hz = tone == TONE_440 ? 440U : tone == TONE_880 ? 880U :
                  tone == TONE_MELODY ? melody[0] : 0U;
    set_frequency(hz);
    note_end = now + (tone == TONE_MELODY ? 240U : 1800U);
}

void audio_stop(void)
{
    audio_playing = false;
    audio_frequency = 0;
    /* Keep the phase advancing until the envelope reaches zero. */
    target = 0;
}

void audio_set_volume(unsigned percent)
{
    audio_volume = percent > 100U ? 100U : percent;
    target = audio_frequency ? MAX_AMPLITUDE * audio_volume / 100U : 0U;
}

void audio_update(uint32_t now)
{
    if (audio_error && ready) {
        ready = false;
        audio_stop();
        HAL_TIM_Base_Stop(&timer);
        HAL_DAC_Stop_DMA(&dac, DAC_CHANNEL_1);
    }
    if (!audio_playing || !tick_due(now, note_end)) return;
    if (current_tone != TONE_MELODY || ++note == sizeof(melody) / sizeof(melody[0])) {
        audio_stop();
        return;
    }
    if (melody[note]) set_frequency(melody[note]);
    else {
        audio_frequency = 0;
        target = 0;
    }
    note_end = now + (melody[note] ? 240U : 45U);
}

void DMA1_Stream0_IRQHandler(void) { HAL_DMA_IRQHandler(&dma); }
void TIM6_DAC_IRQHandler(void) { HAL_DAC_IRQHandler(&dac); }
void HAL_DAC_ConvHalfCpltCallbackCh1(DAC_HandleTypeDef *handle) { if (handle == &dac) render(0); }
void HAL_DAC_ConvCpltCallbackCh1(DAC_HandleTypeDef *handle) { if (handle == &dac) render(HALF_SAMPLES); }
void HAL_DAC_ErrorCallbackCh1(DAC_HandleTypeDef *handle) { if (handle == &dac) audio_error = 0x402U; }
void HAL_DAC_DMAUnderrunCallbackCh1(DAC_HandleTypeDef *handle) { if (handle == &dac) audio_error = 0x403U; }
