#define DEBUG_UNIT CONFIGURATION_SERVICER
#ifndef DEBUG_PRINT_ENABLE_CONFIGURATION_SERVICER
#define DEBUG_PRINT_ENABLE_CONFIGURATION_SERVICER 1
#endif
#include "debug_print.h"

#include <stdio.h>
#include <string.h>
#include <platform.h>
#include <xassert.h>
#include <xcore/interrupt.h>

#include "quadflashlib.h"
#include "platform/platform_conf.h"
#include "servicer.h"
#include "configuration_servicer.h"
#include "configuration_common.h"
#include "platform/driver_instances.h"

static uint8_t vnr_value = 0;

static enum e_pipeline_processing_stages channel_0_stage = PIPELINE_STAGE_AGC;
static enum e_pipeline_processing_stages channel_1_stage = PIPELINE_STAGE_AEC;

// The AGC stage and this servicer are on tile 0. Without the AGC code, the
// link of tile 1 does not change.
#if ON_TILE(0)

// The bits of the float 10000. A float from 0 to 10000 has bits that are not
// more than this value. A negative number, an infinity and a NaN have bits
// that are more. So the servicer task needs no float operation for the check.
#define AGC_GAIN_LIMIT_BITS (0x461C4000)

enum e_agc_values
{
    AGC_VALUE_ADAPT = 0,
    AGC_VALUE_GAIN,
    AGC_VALUE_MAX_GAIN,
    AGC_VALUE_MIN_GAIN,
    AGC_VALUE_LOSS_CONTROL,
    NUM_AGC_VALUES,
};

// The servicer task and the AGC stage task share the AGC values without a
// lock, because a lock can stall the audio loop. Each field is one word. The
// servicer writes the value, then increments the count. The AGC stage applies
// the value when the count changes. A gain is the bits of a float.
typedef struct {
    volatile uint32_t value;
    volatile uint32_t count;
} agc_request_t;

static agc_request_t agc_requests[NUM_AGC_VALUES];
// Only the AGC stage task uses the applied counts.
static uint32_t agc_applied_counts[NUM_AGC_VALUES];
// The AGC stage writes the values of the AGC here after each frame.
static volatile uint32_t agc_reports[NUM_AGC_VALUES];
// The first AGC command from the host sets this flag. Before that, the AGC
// stage does no work for the AGC commands, so a device that gets no AGC
// command runs the AGC stage of version 1.3.1.
static volatile uint32_t agc_sync_enabled;
// The AGC stage sets this flag when the reports hold the values of a frame.
static volatile uint32_t agc_reports_valid;

static int agc_value_is_gain(enum e_agc_values agc_value)
{
    return agc_value == AGC_VALUE_GAIN || agc_value == AGC_VALUE_MAX_GAIN || agc_value == AGC_VALUE_MIN_GAIN;
}

static control_ret_t agc_read(enum e_agc_values agc_value, uint8_t *payload, size_t payload_len)
{
    size_t value_len = agc_value_is_gain(agc_value) ? sizeof(float) : sizeof(uint8_t);
    uint32_t value;

    if (payload_len != 1 + value_len)
    {
        return SERVICER_WRONG_COMMAND_LEN;
    }

    agc_sync_enabled = 1;
    if (!agc_reports_valid)
    {
        // The AGC stage writes the reports with the next frame.
        return SERVICER_COMMAND_RETRY;
    }

    value = agc_reports[agc_value];
    memcpy(&payload[1], &value, value_len);
    return CONTROL_SUCCESS;
}

static control_ret_t agc_write(enum e_agc_values agc_value, const uint8_t *payload, size_t payload_len)
{
    uint32_t value = 0;

    if (agc_value_is_gain(agc_value))
    {
        if (payload_len != sizeof(float))
        {
            return SERVICER_WRONG_COMMAND_LEN;
        }
        memcpy(&value, payload, sizeof(float));
        if (value > AGC_GAIN_LIMIT_BITS)
        {
            return SERVICER_WRONG_PAYLOAD;
        }
    }
    else
    {
        if (payload_len != sizeof(uint8_t))
        {
            return SERVICER_WRONG_COMMAND_LEN;
        }
        if (payload[0] > 1)
        {
            return SERVICER_WRONG_PAYLOAD;
        }
        value = payload[0];
    }

    agc_requests[agc_value].value = value;
    agc_requests[agc_value].count++;
    agc_sync_enabled = 1;
    return CONTROL_SUCCESS;
}

static float_s32_t agc_gain_from_bits(uint32_t bits)
{
    float gain;

    memcpy(&gain, &bits, sizeof(float));
    return f32_to_float_s32(gain);
}

static uint32_t agc_gain_to_bits(float_s32_t gain_s32)
{
    float gain = float_s32_to_float(gain_s32);
    uint32_t bits;

    memcpy(&bits, &gain, sizeof(float));
    return bits;
}

// Sets the loss control values of AGC_PROFILE_COMMS of lib_agc and starts the
// loss control state again. The ASR profile has a background power factor of
// 0. That factor brings the near background power estimate to 0, and the
// estimate cannot become more than 0 again.
static void agc_enable_loss_control(agc_state_t *agc)
{
    agc->config.lc_n_frame_far = 17;
    agc->config.lc_n_frame_near = 34;
    agc->config.lc_corr_threshold = f32_to_float_s32(0.993);
    agc->config.lc_bg_power_gamma = f32_to_float_s32(1.002);
    agc->config.lc_gamma_inc = f32_to_float_s32(1.005);
    agc->config.lc_gamma_dec = f32_to_float_s32(0.995);
    agc->config.lc_far_delta = f32_to_float_s32(300);
    agc->config.lc_near_delta = f32_to_float_s32(50);
    agc->config.lc_near_delta_far_active = f32_to_float_s32(100);
    agc->config.lc_gain_max = f32_to_float_s32(1);
    agc->config.lc_gain_double_talk = f32_to_float_s32(0.9);
    agc->config.lc_gain_silence = f32_to_float_s32(0.1);
    agc->config.lc_gain_min = f32_to_float_s32(0.022387);

    agc->lc_t_far = 0;
    agc->lc_t_near = 0;
    agc->lc_near_power_est = f32_to_float_s32(0.00001F);
    agc->lc_far_power_est = f32_to_float_s32(0.01F);
    agc->lc_near_bg_power_est = f32_to_float_s32(0.01F);
    agc->lc_gain = f32_to_float_s32(1);
    agc->lc_far_bg_power_est = f32_to_float_s32(0.01F);
    agc->lc_corr_val = f32_to_float_s32(0);

    agc->config.lc_enabled = 1;
}

static void agc_apply(agc_state_t *agc, enum e_agc_values agc_value, uint32_t value)
{
    switch (agc_value)
    {
        case AGC_VALUE_ADAPT:
            agc->config.adapt = value;
            break;
        case AGC_VALUE_GAIN:
            agc->config.gain = agc_gain_from_bits(value);
            break;
        case AGC_VALUE_MAX_GAIN:
            agc->config.max_gain = agc_gain_from_bits(value);
            break;
        case AGC_VALUE_MIN_GAIN:
            agc->config.min_gain = agc_gain_from_bits(value);
            break;
        case AGC_VALUE_LOSS_CONTROL:
            if (value == 0)
            {
                agc->config.lc_enabled = 0;
            }
            else if (agc->config.lc_enabled == 0)
            {
                agc_enable_loss_control(agc);
            }
            break;
        default:
            break;
    }
}

void configuration_agc_sync(agc_state_t *agc)
{
    if (!agc_sync_enabled)
    {
        return;
    }

    for (int i = 0; i < NUM_AGC_VALUES; i++)
    {
        uint32_t count = agc_requests[i].count;

        if (count != agc_applied_counts[i])
        {
            agc_apply(agc, i, agc_requests[i].value);
            agc_applied_counts[i] = count;
        }
    }

    agc_reports[AGC_VALUE_ADAPT] = agc->config.adapt;
    agc_reports[AGC_VALUE_GAIN] = agc_gain_to_bits(agc->config.gain);
    agc_reports[AGC_VALUE_MAX_GAIN] = agc_gain_to_bits(agc->config.max_gain);
    agc_reports[AGC_VALUE_MIN_GAIN] = agc_gain_to_bits(agc->config.min_gain);
    agc_reports[AGC_VALUE_LOSS_CONTROL] = agc->config.lc_enabled;
    agc_reports_valid = 1;
}

#define FLASH_COMMAND_READ_STATUS_1 (0x05)
#define FLASH_COMMAND_READ_STATUS_2 (0x35)
#define FLASH_COMMAND_READ_ID       (0x9F)
#define FLASH_ID_LEN                (3)
#define FLASH_STATUS_PAYLOAD_LEN    (1 + 2 + FLASH_ID_LEN)

// Sends one read command to the flash. The flash driver masks the interrupts
// for each transfer in the same way.
static int flash_read_command(unsigned int command, uint8_t *data, size_t len)
{
    int ret;

    interrupt_mask_all();
    ret = fl_command(command, NULL, 0, data, len);
    interrupt_unmask_all();
    return ret;
}

// Reads status registers 1 and 2 and the JEDEC ID of the flash. It sends only
// read commands. A write command on this path can stop the boot of the device:
// the quad enable bit is in status register 2.
static control_ret_t flash_status_read(uint8_t *payload, size_t payload_len)
{
    uint32_t dummy = 0;
    int failed = 0;

    if (payload_len != FLASH_STATUS_PAYLOAD_LEN)
    {
        return SERVICER_WRONG_COMMAND_LEN;
    }

    // The flash library is not safe for calls from two tasks. The lock keeps
    // new operations out of the queue of the flash task. The read returns
    // when the flash task has completed all earlier operations. The flash
    // task then waits, and the library is connected.
    rtos_qspi_flash_lock(qspi_flash_ctx);
    rtos_qspi_flash_read(qspi_flash_ctx, (uint8_t *) &dummy, 0, sizeof(dummy));
    failed |= flash_read_command(FLASH_COMMAND_READ_STATUS_1, &payload[1], 1);
    failed |= flash_read_command(FLASH_COMMAND_READ_STATUS_2, &payload[2], 1);
    failed |= flash_read_command(FLASH_COMMAND_READ_ID, &payload[3], FLASH_ID_LEN);
    rtos_qspi_flash_unlock(qspi_flash_ctx);

    return failed ? CONTROL_ERROR : CONTROL_SUCCESS;
}

#endif /* ON_TILE(0) */

void configuration_servicer_init(servicer_t *servicer)
{
    // Servicer resource info
    static control_resource_info_t cfg_res_info[NUM_RESOURCES_CONFIGURATION_SERVICER];

    memset(servicer, 0, sizeof(servicer_t));
    servicer->id = CONFIGURATION_SERVICER_RESID;
    servicer->start_io = 0;
    servicer->num_resources = NUM_RESOURCES_CONFIGURATION_SERVICER;

    servicer->res_info = &cfg_res_info[0];
    // Servicer resource
    servicer->res_info[0].resource = CONFIGURATION_SERVICER_RESID;
    servicer->res_info[0].command_map.num_commands = NUM_CONFIGURATION_SERVICER_RESID_CMDS;
    servicer->res_info[0].command_map.commands = configuration_servicer_resid_cmd_map;
}

void configuration_servicer(void *args) {
    device_control_servicer_t servicer_ctx;

    servicer_t *servicer = (servicer_t*)args;
    xassert(servicer != NULL);

    control_resid_t *resources = (control_resid_t*)pvPortMalloc(servicer->num_resources * sizeof(control_resid_t));
    for(int i=0; i<servicer->num_resources; i++)
    {
        resources[i] = servicer->res_info[i].resource;
    }

    control_ret_t dc_ret;
    // rtos_printf("Calling device_control_servicer_register(), servicer ID %d, on tile %d, core %d.\n", servicer->id, THIS_XCORE_TILE, rtos_core_id_get());

    dc_ret = device_control_servicer_register(&servicer_ctx,
                                            device_control_ctxs,
                                            1,
                                            resources, servicer->num_resources);
    // rtos_printf("Out of device_control_servicer_register(), servicer ID %d, on tile %d. servicer_ctx address = 0x%x\n", servicer->id, THIS_XCORE_TILE, &servicer_ctx);

    vPortFree(resources);

    for(;;){
        device_control_servicer_cmd_recv(&servicer_ctx, configuration_servicer_read_cmd, configuration_servicer_write_cmd, servicer, RTOS_OSAL_WAIT_FOREVER);
    }
}

control_ret_t configuration_servicer_read_cmd(control_resource_info_t *res_info, control_cmd_t cmd, uint8_t *payload, size_t payload_len)
{
    control_ret_t ret = CONTROL_SUCCESS;
    uint8_t cmd_id = CONTROL_CMD_CLEAR_READ(cmd);
    int32_t value_i32 = 0;
    float value_f = 0.0;
    uint8_t gpio_val;

    memset(payload, 0, payload_len);

    // rtos_printf("configuration_servicer_read_cmd, cmd_id: %d.\n", cmd_id);

    // For read commands, payload[0] is reserved from status.
    switch (cmd_id)
    {
        case CONFIGURATION_SERVICER_RESID_VNR_VALUE:
        {
            // rtos_printf("CONFIGURATION_SERVICER_RESID_VNR\n");
            payload[0] = 0;
            payload[1] = vnr_value;
        }
        break;
        case CONFIGURATION_SERVICER_RESID_CHANNEL_0_STAGE:
        {
            payload[0] = 0;
            payload[1] = channel_0_stage;
        }
        break;
        case CONFIGURATION_SERVICER_RESID_CHANNEL_1_STAGE:
        {
            payload[0] = 0;
            payload[1] = channel_1_stage;
        }
        break;
#if ON_TILE(0)
        case CONFIGURATION_SERVICER_RESID_AGC_ADAPT:
        case CONFIGURATION_SERVICER_RESID_AGC_GAIN:
        case CONFIGURATION_SERVICER_RESID_AGC_MAX_GAIN:
        case CONFIGURATION_SERVICER_RESID_AGC_MIN_GAIN:
        case CONFIGURATION_SERVICER_RESID_AGC_LOSS_CONTROL:
        {
            ret = agc_read(cmd_id - CONFIGURATION_SERVICER_RESID_AGC_ADAPT, payload, payload_len);
            payload[0] = ret;
        }
        break;
        case CONFIGURATION_SERVICER_RESID_FLASH_STATUS:
        {
            ret = flash_status_read(payload, payload_len);
            payload[0] = ret;
        }
        break;
#endif
        default:
        {
            // rtos_printf("CONFIGURATION_SERVICER UNHANDLED COMMAND!!!\n");
            ret = CONTROL_BAD_COMMAND;
            payload[0] = ret;
        }
        break;
    }

    return ret;
}

control_ret_t configuration_servicer_write_cmd(control_resource_info_t *res_info, control_cmd_t cmd, const uint8_t *payload, size_t payload_len)
{
    control_ret_t ret = CONTROL_SUCCESS;
    uint32_t val;

    uint8_t cmd_id = CONTROL_CMD_CLEAR_READ(cmd);
    // rtos_printf("configuration_servicer_write_cmd cmd_id %d.\n", cmd_id);

    switch (cmd_id)
    {
        case CONFIGURATION_SERVICER_RESID_CHANNEL_0_STAGE:
        {
            if (payload_len == 1 && payload[0] <= PIPELINE_STAGE_REF)
            {
                channel_0_stage = payload[0];
            }
        }
        break;
        case CONFIGURATION_SERVICER_RESID_CHANNEL_1_STAGE:
        {
            if (payload_len == 1 && payload[0] <= PIPELINE_STAGE_REF)
            {
                channel_1_stage = payload[0];
            }
        }
        break;
#if ON_TILE(0)
        case CONFIGURATION_SERVICER_RESID_AGC_ADAPT:
        case CONFIGURATION_SERVICER_RESID_AGC_GAIN:
        case CONFIGURATION_SERVICER_RESID_AGC_MAX_GAIN:
        case CONFIGURATION_SERVICER_RESID_AGC_MIN_GAIN:
        case CONFIGURATION_SERVICER_RESID_AGC_LOSS_CONTROL:
        {
            ret = agc_write(cmd_id - CONFIGURATION_SERVICER_RESID_AGC_ADAPT, payload, payload_len);
        }
        break;
#endif
        default:
        {
            // rtos_printf("CONFIGURATION_SERVICER UNHANDLED COMMAND!!!\n");
            ret = CONTROL_BAD_COMMAND;
        }
        break;
    }

    return ret;
}

void configuration_push_vnr_value(int value)
{
    if (value > 100) value = 100;
    if (value < 0) value = 0;
    vnr_value = value;
}

enum e_pipeline_processing_stages configuration_get_channel_0_stage()
{
    return channel_0_stage;
}

enum e_pipeline_processing_stages configuration_get_channel_1_stage()
{
    return channel_1_stage;
}

void configuration_read(uint8_t zone)
{
    // configuration_t c;

    // configuration_read_from_flash(zone, )
}