#pragma once
#include "epd_internals.h"
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

extern const EpdWaveform MY_WAVEFORM; // 清晰档完整刷新波形

/** @brief 在高层驱动初始化前准备刷新波形 */
void my_waveform_init(void);

/** @brief 获取均衡及快速档的灰阶波形，不可用时返回 NULL */
const EpdWaveform* my_waveform_fast(void);

/** @brief 获取阅读抗锯齿使用的八级灰 GL 波形 */
const EpdWaveform* my_waveform_gray8(void);

/** @brief 获取短 DU 局刷波形 */
const EpdWaveform* my_waveform_short_du(void);

/** @brief 获取快速档普通局刷使用的十四相 DU 波形 */
const EpdWaveform* my_waveform_fast_du(void);

/** @brief 获取黑白切页的条带擦白与重绘波形 */
const EpdWaveform* my_waveform_wipe_reveal(void);

/** @brief 获取黑白切页使用的短条带擦白与重绘波形 */
const EpdWaveform* my_waveform_wipe_reveal_short(void);

/**
 * @brief 获取指定刷新档位的 DU 擦白与 GL 灰阶重绘波形
 * @note 空间条带延迟由渲染器添加，不占用灰阶索引
 */
const EpdWaveform* my_waveform_wipe_gl(int profile);

/**
 * inkdesk: charge ladder of the game mode (MODE_DU4) for each framebuffer
 * gray: 0 black .. the swing (my_waveform_game_swing) white, the two grays in
 * between. Used by the pulse scan (pulse_plan.h).
 */
void my_waveform_game_charges(uint8_t charge_of_gray[16]);

/** inkdesk: pushes of a full black/white swing in the game mode now (default CONFIG_METALIO_GAME_SWING_FRAMES). */
int my_waveform_game_swing(void);

/**
 * inkdesk: the game mode's two gray charges (pushes from black), 0 < dark <
 * light < swing; dark = -1 restores the default. Rebuilds the game table:
 * never while a waveform runs (the BSP holds the panel mutex). False if out
 * of range (nothing changed).
 */
bool my_waveform_set_game_grays(int dark, int light);

/**
 * inkdesk: swing (pushes for a full black/white move, 6 .. the source DU's
 * 20) and the two gray charges together; dark = -1 for the default grays.
 * Same rules as my_waveform_set_game_grays.
 */
bool my_waveform_set_game_ladder(int swing, int dark, int light);
/** inkdesk: the largest swing my_waveform_set_game_ladder takes. */
int my_waveform_game_max_swing(void);

#ifdef __cplusplus
}
#endif
