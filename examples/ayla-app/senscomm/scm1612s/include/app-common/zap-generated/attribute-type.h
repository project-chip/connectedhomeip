#pragma once

#ifdef __cplusplus
#include_next <app-common/zap-generated/attribute-type.h>
#else
/* Attribute type IDs used by the EasyLink bulb and plug C callbacks. */
enum
{
    ZCL_BOOLEAN_ATTRIBUTE_TYPE = 0x10,
    ZCL_INT8U_ATTRIBUTE_TYPE = 0x20,
};
#endif
