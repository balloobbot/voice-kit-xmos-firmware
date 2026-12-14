#pragma once

#include "agc_api.h"
#include "servicer.h"

#define CONFIGURATION_SERVICER_RESID                    (241)
#define NUM_RESOURCES_CONFIGURATION_SERVICER            (1) // Configuration servicer

#define CONFIGURATION_SERVICER_RESID_VNR_VALUE          0x00

#define CONFIGURATION_SERVICER_RESID_CHANNEL_0_STAGE    0x30
#define CONFIGURATION_SERVICER_RESID_CHANNEL_1_STAGE    0x40

// The AGC commands are in the order of the AGC values in configuration_servicer.c.
#define CONFIGURATION_SERVICER_RESID_AGC_ADAPT          0x50
#define CONFIGURATION_SERVICER_RESID_AGC_GAIN           0x51
#define CONFIGURATION_SERVICER_RESID_AGC_MAX_GAIN       0x52
#define CONFIGURATION_SERVICER_RESID_AGC_MIN_GAIN       0x53
#define CONFIGURATION_SERVICER_RESID_AGC_LOSS_CONTROL   0x54
// Read only.
#define CONFIGURATION_SERVICER_RESID_FLASH_STATUS       0x60

// The servicer does not use the command map. The map does not have the AGC commands and the flash status command.
#define NUM_CONFIGURATION_SERVICER_RESID_CMDS           3

static control_cmd_info_t configuration_servicer_resid_cmd_map[] =
{
    { CONFIGURATION_SERVICER_RESID_VNR_VALUE, 1, sizeof(uint8_t), CMD_READ_ONLY },
    { CONFIGURATION_SERVICER_RESID_CHANNEL_0_STAGE, 1, sizeof(uint8_t), CMD_READ_WRITE },
    { CONFIGURATION_SERVICER_RESID_CHANNEL_1_STAGE, 1, sizeof(uint8_t), CMD_READ_WRITE },
};

enum e_pipeline_processing_stages
{
    PIPELINE_STAGE_NONE = 0,
    PIPELINE_STAGE_AEC = 1,
    PIPELINE_STAGE_IC = 2,
    PIPELINE_STAGE_NS = 3,
    PIPELINE_STAGE_AGC = 4,
    // The echo reference at 16 kHz. While a channel has this stage, the IC stage gives the reference too.
    PIPELINE_STAGE_REF = 5,
};
// typedef struct {
//     uint8_t hdr;
//     uint8_t resid;
//     uint8_t reg;
//     uint8_t crc8;
//     uint8_t data[4];
// } configuration_data_t;

// static configuration_data_t configuration_data_map[] = 
// {
//     { 0xA5, CONFIGURATION_SERVICER_RESID, CONFIGURATION_SERVICER_RESID_LINEOUT_VOLUME, 0, 0, 0, 0, 0},
//     { 0xA5, CONFIGURATION_SERVICER_RESID, CONFIGURATION_SERVICER_RESID_HEADPHONE_VOLUME, 0, 0, 0, 0, 0},
// };

void configuration_servicer(void *args);

void configuration_servicer_init(servicer_t *servicer);

control_ret_t configuration_servicer_read_cmd(control_resource_info_t *res_info, control_cmd_t cmd, uint8_t *payload, size_t payload_len);

control_ret_t configuration_servicer_write_cmd(control_resource_info_t *res_info, control_cmd_t cmd, const uint8_t *payload, size_t payload_len);

void configuration_push_vnr_value(int value);

enum e_pipeline_processing_stages configuration_get_channel_0_stage();
enum e_pipeline_processing_stages configuration_get_channel_1_stage();

// Applies the AGC requests from the host and reports the AGC values. Call it from the AGC stage, one time for each frame.
// It does nothing until the host sends the first AGC command.
void configuration_agc_sync(agc_state_t *agc);