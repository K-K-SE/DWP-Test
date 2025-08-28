/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2024 SoftAtHome
**
** Redistribution and use in source and binary forms, with or
** without modification, are permitted provided that the following
** conditions are met:
**
** 1. Redistributions of source code must retain the above copyright
** notice, this list of conditions and the following disclaimer.
**
** 2. Redistributions in binary form must reproduce the above
** copyright notice, this list of conditions and the following
** disclaimer in the documentation and/or other materials provided
** with the distribution.
**
** Subject to the terms and conditions of this license, each
** copyright holder and contributor hereby grants to those receiving
** rights under this license a perpetual, worldwide, non-exclusive,
** no-charge, royalty-free, irrevocable (except for failure to
** satisfy the conditions of this license) patent license to make,
** have made, use, offer to sell, sell, import, and otherwise
** transfer this software, where such license applies only to those
** patent claims, already acquired or hereafter acquired, licensable
** by such copyright holder or contributor that are necessarily
** infringed by:
**
** (a) their Contribution(s) (the licensed copyrights of copyright
** holders and non-copyrightable additions of contributors, in
** source or binary form) alone; or
**
** (b) combination of their Contribution(s) with the work of
** authorship to which such Contribution(s) was added by such
** copyright holder or contributor, if, at the time the Contribution
** is added, such addition causes such combination to be necessarily
** infringed. The patent license shall not apply to any other
** combinations which include the Contribution.
**
** Except as expressly stated above, no rights or licenses from any
** copyright holder or contributor is granted under this license,
** whether expressly, by implication, estoppel or otherwise.
**
** DISCLAIMER
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
** CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
** INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
** MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
** DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDERS OR
** CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF
** USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
** AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
** LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
** ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
** POSSIBILITY OF SUCH DAMAGE.
**
****************************************************************************/

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <debug/sahtrace.h>
#include <assert.h>

#include "wld.h"
#include "wld_apMld.h"
#include "wld_util.h"
#include "wld_accesspoint.h"
#include "wld_ssid.h"
#include "wld_radio.h"
#include "wld_assocdev.h"
#include "Utils/wld_autoCommitMgr.h"
#include "swl/swl_assert.h"
#include "swl/swl_string.h"

#define ME "apTtlm"

typedef enum {
    TTLM_NEGOTIATION_NOT_SUPPORTED = 0,
    TTLM_NEGOTIATION_SAME_LINK_SET_DL_UL,
    TTLM_NEGOTIATION_RESERVED,
    TTLM_NEGOTIATION_PER_TID_MAPPING_SUPPORTED,
} wld_TIDtoLinkMapping_e;

static amxd_status_t s_validateTID(uint32_t tid) {
    if(tid > 7) {
        SAH_TRACEZ_ERROR(ME, "TID value must be between 0 and 7. Got %u", tid);
        return amxd_status_invalid_value;
    }
    return amxd_status_ok;
}

static amxd_status_t s_validateDirection(const char* direction) {
    if((strcmp(direction, "Uplink") != 0) &&
       (strcmp(direction, "Downlink") != 0) &&
       (strcmp(direction, "Bidirectional") != 0)) {
        SAH_TRACEZ_ERROR(ME, "Invalid direction: %s", direction);
        return amxd_status_invalid_value;
    }
    return amxd_status_ok;
}

static amxd_status_t s_parseLinkIDs(const char* linkIdCsv, uint32_t** linkIDs, size_t* count) {
    amxd_status_t status = amxd_status_ok;
    amxc_var_t linkIdVar;
    amxc_var_t* parsedLink = NULL;

    amxc_var_init(&linkIdVar);

    if((linkIdCsv == NULL) || (strlen(linkIdCsv) == 0)) {
        *linkIDs = NULL;
        *count = 0;
        goto exit;
    }

    amxc_var_set(csv_string_t, &linkIdVar, linkIdCsv);
    amxc_var_cast(&linkIdVar, AMXC_VAR_ID_LIST);

    *count = 0;
    amxc_var_for_each(parsedLink, &linkIdVar) {
        (*count)++;
    }

    if(*count > 0) {
        *linkIDs = (uint32_t*) calloc(*count, sizeof(uint32_t));
        if(*linkIDs == NULL) {
            status = amxd_status_unknown_error;
            goto exit;
        }

        int i = 0;
        amxc_var_for_each(parsedLink, &linkIdVar) {
            int32_t val = amxc_var_dyncast(int32_t, parsedLink);

            if((val < 0) || (val > 15)) {
                SAH_TRACEZ_ERROR(ME, "Invalid LinkID value: %s", amxc_var_constcast(cstring_t, parsedLink));
                status = amxd_status_invalid_value;
                goto exit;
            }
            (*linkIDs)[i++] = (uint32_t) val;
        }
    } else {
        *linkIDs = NULL;
    }

exit:
    if((status != amxd_status_ok) && (*linkIDs != NULL)) {
        free(*linkIDs);
        *linkIDs = NULL;
        *count = 0;
    }
    amxc_var_clean(&linkIdVar);
    return status;
}

static amxd_status_t s_validateLinkIDsExist(wld_mld_t* pMld, const uint32_t* linkIDs, size_t count) {
    amxd_status_t status = amxd_status_ok;

    for(size_t i = 0; i < count; i++) {
        uint32_t linkId = linkIDs[i];
        bool link_found = false;

        amxc_llist_for_each(it, &pMld->links) {
            wld_mldLink_t* link = amxc_llist_it_get_data(it, wld_mldLink_t, it);
            if(link->linkId == (int16_t) linkId) {
                link_found = true;
                break;
            }
        }

        if(!link_found) {
            SAH_TRACEZ_ERROR(ME, "LinkID %u does not exist in the APMLD's link set", linkId);
            status = amxd_status_invalid_value;
            break;
        }
    }

    return status;
}

static bool s_isDuplicateEntry(amxd_object_t* tidLinkMapTemplate,
                               uint32_t tid,
                               const char* direction) {
    amxd_object_for_each(instance, it, tidLinkMapTemplate) {
        amxd_object_t* TIDLinkMapObj = amxc_container_of(it, amxd_object_t, it);
        ASSERT_NOT_NULL(TIDLinkMapObj, NULL, ME, "NULL");
        uint32_t existing_tid = amxd_object_get_uint32_t(TIDLinkMapObj, "TID", NULL);
        const char* existing_direction = amxd_object_get_cstring_t(TIDLinkMapObj, "Direction", NULL);

        if((existing_tid == tid) && (strcmp(existing_direction, direction) == 0)) {
            SAH_TRACEZ_WARNING(ME, "Duplicate entry found for TID %u with direction %s", tid, direction);
            return true;
        }
    }
    return false;
}

static amxd_status_t s_createTIDLinkMapEntry(amxd_object_t* parentObj,
                                             uint32_t tid,
                                             const char* direction,
                                             const char* linkIdCsv,
                                             bool enable) {
    amxd_trans_t trans;
    amxd_status_t status = amxd_status_ok;
    amxd_trans_init(&trans);
    ASSERT_TRANSACTION_INIT(parentObj, &trans, amxd_status_unknown_error, ME,
                            "trans init failure");

    amxd_trans_add_inst(&trans, 0, NULL);

    amxd_trans_set_uint32_t(&trans, "TID", tid);
    amxd_trans_set_cstring_t(&trans, "Direction", direction);
    amxd_trans_set_cstring_t(&trans, "LinkID", linkIdCsv);
    amxd_trans_set_bool(&trans, "Enable", enable);

    status = swl_object_finalizeTransactionOnLocalDm(&trans);

    return status;
}

amxd_status_t _addTIDLinkMapEntry(amxd_object_t* object,
                                  amxd_function_t* func _UNUSED,
                                  amxc_var_t* args,
                                  amxc_var_t* ret _UNUSED) {
    SAH_TRACEZ_IN(ME);
    amxd_status_t status = amxd_status_ok;
    uint32_t* linkIds = NULL;
    size_t linkIdsCount = 0;

    uint32_t tid = GET_UINT32(args, "tid");
    const char* direction = GET_CHAR(args, "direction");
    const char* linkIdCsv = GET_CHAR(args, "linkId");
    bool enable = GET_BOOL(args, "enable");

    status = s_validateTID(tid);
    if(status != amxd_status_ok) {
        goto exit;
    }

    status = s_validateDirection(direction);
    if(status != amxd_status_ok) {
        goto exit;
    }

    status = s_parseLinkIDs(linkIdCsv, &linkIds, &linkIdsCount);
    if(status != amxd_status_ok) {
        goto exit;
    }

    wld_mld_t* pMld = object->priv;
    ASSERT_NOT_NULL(pMld, amxd_status_unknown_error, ME, "No apMld ctx");
    status = s_validateLinkIDsExist(pMld, linkIds, linkIdsCount);
    if(status != amxd_status_ok) {
        goto exit;
    }

    wld_TIDtoLinkMapping_e tidLinkMapCapability = TTLM_NEGOTIATION_PER_TID_MAPPING_SUPPORTED;
    amxd_object_t* tidLinkMapTemplate = amxd_object_findf(object, "TIDLinkMap");

    switch(tidLinkMapCapability) {
    case TTLM_NEGOTIATION_NOT_SUPPORTED:
        SAH_TRACEZ_WARNING(ME, "TTLM Negotitaion is not supported");
        status = amxd_status_invalid_action;
        break;
    case TTLM_NEGOTIATION_SAME_LINK_SET_DL_UL:
        if(strcmp(direction, "Bidirectional") != 0) {
            SAH_TRACEZ_ERROR(ME, "Direction must be Bidirectional for this capability");
            status = amxd_status_invalid_value;
            break;
        }
        if(s_isDuplicateEntry(tidLinkMapTemplate, tid, direction)) {
            status = amxd_status_invalid_value;
            break;
        }
        if(amxd_object_get_instance_count(tidLinkMapTemplate) > 0) {
            amxd_object_t* first_instance = NULL;
            amxc_llist_t* children_list = &tidLinkMapTemplate->instances;

            amxc_llist_it_t* first_it = amxc_llist_get_first(children_list);
            if(first_it) {
                first_instance = amxc_container_of(first_it, amxd_object_t, it);
            }

            if(!first_instance) {
                status = amxd_status_unknown_error;
                break;
            }
            const char* firstLinkIdCsv = amxd_object_get_cstring_t(first_instance, "LinkID", NULL);
            if(strcmp(linkIdCsv, firstLinkIdCsv) != 0) {
                SAH_TRACEZ_ERROR(ME, "LinkIDs [%s] do not match the first entry's [%s]", linkIdCsv, firstLinkIdCsv);
                free((void*) firstLinkIdCsv);
                status = amxd_status_invalid_value;
                break;
            }
            free((void*) firstLinkIdCsv);
        }
        break;
    case TTLM_NEGOTIATION_PER_TID_MAPPING_SUPPORTED:
        if(s_isDuplicateEntry(tidLinkMapTemplate, tid, direction)) {
            status = amxd_status_invalid_value;
            break;
        }
        break;
    default:
        status = amxd_status_invalid_action;
        break;
    }

    if(status != amxd_status_ok) {
        goto exit;
    }

    status = s_createTIDLinkMapEntry(tidLinkMapTemplate, tid, direction, linkIdCsv, enable);

exit:
    if(linkIds != NULL) {
        free(linkIds);
    }

    SAH_TRACEZ_OUT(ME);
    return status;
}

amxd_status_t _wld_apMld_tidLinkMap_addInst_oaf(amxd_object_t* object,
                                                amxd_param_t* param,
                                                amxd_action_t reason,
                                                const amxc_var_t* const args,
                                                amxc_var_t* const retval,
                                                void* priv) {
    amxd_status_t status = amxd_action_object_add_inst(object, param, reason, args, retval, priv);
    ASSERT_EQUALS(status, amxd_status_ok, status, ME, "TIDLinkMap instance creation failed with error: %d", status);

    uint32_t instIndex = GET_UINT32(retval, "index");
    amxd_object_t* instance = amxd_object_get_instance(object, NULL, instIndex);
    ASSERT_NOT_NULL(instance, amxd_status_unknown_error, ME, "No instance found at index %u", instIndex);

    amxd_object_t* parentObj = amxd_object_get_parent(object);
    wld_mld_t* pMld_internal = (wld_mld_t*) parentObj->priv;
    ASSERT_NOT_NULL(pMld_internal, amxd_status_unknown_error, ME, "No internal MLD context");

    amxc_var_t* params = amxc_var_get_key(args, "parameters", AMXC_VAR_FLAG_DEFAULT);
    uint32_t tid = GET_UINT32(params, "TID");
    const char* direction = GET_CHAR(params, "Direction");
    const char* linkIdCsv = GET_CHAR(params, "LinkID");
    bool enable = GET_BOOL(params, "Enable");

    SAH_TRACEZ_INFO(ME, "Add new TIDLinkMap instance, TID %u, Direction %s, LinkID %s",
                    tid, direction, linkIdCsv);

    wld_tidLinkMap_t* pEntry = (wld_tidLinkMap_t*) calloc(1, sizeof(wld_tidLinkMap_t));
    ASSERT_NOT_NULL(pEntry, amxd_status_unknown_error, ME, "Memory allocation failed");

    pEntry->tid = tid;
    pEntry->direction = strdup(direction);
    pEntry->enable = enable;

    if(s_parseLinkIDs(linkIdCsv, &pEntry->linkIDs, &pEntry->linkIDCount) != amxd_status_ok) {
        free(pEntry->direction);
        free(pEntry);
        return amxd_status_invalid_value;
    }

    instance->priv = pEntry;
    pEntry->obj = instance;

    amxc_llist_it_init(&pEntry->it);
    amxc_llist_append(&pMld_internal->tidLinkMapList, &pEntry->it);

    return status;
}

amxd_status_t _delTIDLinkMapEntry(amxd_object_t* object,
                                  amxd_function_t* func _UNUSED,
                                  amxc_var_t* args,
                                  amxc_var_t* retval _UNUSED) {
    amxd_status_t status = amxd_status_unknown_error;

    uint32_t tid = GET_UINT32(args, "tid");
    const char* direction = GET_CHAR(args, "direction");

    wld_mld_t* pMld = object->priv;
    ASSERT_NOT_NULL(pMld, status, ME, "No APMLD Context found");

    status = wld_apMld_delTIDLinkMapEntry(pMld, tid, direction);

    SAH_TRACEZ_OUT(ME);
    return status;
}

wld_tidLinkMap_t* wld_tidLinkMap_findInstanceByTIDAndDirection(amxd_object_t* tidLinkMapTemplate, uint32_t tid, const char* direction) {
    amxd_object_for_each(instance, it, tidLinkMapTemplate) {
        amxd_object_t* TIDLinkMapObj = amxc_container_of(it, amxd_object_t, it);
        ASSERT_NOT_NULL(TIDLinkMapObj, NULL, ME, "NULL");

        uint32_t existing_tid = amxd_object_get_uint32_t(TIDLinkMapObj, "TID", NULL);
        const char* existing_direction = amxd_object_get_cstring_t(TIDLinkMapObj, "Direction", NULL);

        if((existing_tid == tid) && (strcmp(existing_direction, direction) == 0)) {
            return (wld_tidLinkMap_t*) TIDLinkMapObj->priv;
        }
    }
    return NULL;
}

amxd_status_t wld_apMld_delTIDLinkMapEntry(wld_mld_t* pMld, uint32_t tid, const char* direction) {
    amxd_status_t status = amxd_status_ok;

    ASSERT_NOT_NULL(pMld, amxd_status_unknown_error, ME, "No APMLD Context");
    ASSERT_NOT_NULL(pMld->object, amxd_status_unknown_error, ME, "NULL");

    amxd_object_t* tidLinkMapTemplate = amxd_object_findf(pMld->object, "TIDLinkMap");
    ASSERT_NOT_NULL(tidLinkMapTemplate, amxd_status_unknown_error, ME, "TIDLinkMap object not found");

    wld_tidLinkMap_t* entry = wld_tidLinkMap_findInstanceByTIDAndDirection(tidLinkMapTemplate, tid, direction);

    if(entry == NULL) {
        SAH_TRACEZ_WARNING(ME, "Entry with TID %u and Direction %s not found. Nothing to delete.", tid, direction);
        return amxd_status_ok;
    }

    SAH_TRACEZ_WARNING(ME, "Delete Entry with TID %u and Direction %s", tid, direction);

    status = swl_object_delInstWithTransOnLocalDm(entry->obj);

    return status;
}

amxd_status_t _wld_apMld_tidLinkMap_delInst_odf(amxd_object_t* object,
                                                amxd_param_t* param,
                                                amxd_action_t reason,
                                                const amxc_var_t* const args,
                                                amxc_var_t* const retval,
                                                void* priv) {
    SAH_TRACEZ_IN(ME);
    amxd_status_t status = amxd_action_object_destroy(object, param, reason, args, retval, priv);
    ASSERT_EQUALS(status, amxd_status_ok, status, ME, "TIDLinkMap instance destruction failed: %d", status);
    ASSERT_EQUALS(amxd_object_get_type(object), amxd_object_instance, status, ME, "Object is not an instance");

    wld_tidLinkMap_t* entry = (wld_tidLinkMap_t*) object->priv;
    object->priv = NULL;
    ASSERT_NOT_NULL(entry, status, ME, "No internal TIDLinkMap context found for the instance");

    amxd_object_t* parentObj = amxd_object_get_parent(object);
    wld_mld_t* pMld_internal = (wld_mld_t*) parentObj->priv;
    ASSERT_NOT_NULL(pMld_internal, status, ME, "No internal MLD context found");

    SAH_TRACEZ_WARNING(ME, "Deleting TIDLinkMap entry for TID %u and Direction %s", entry->tid, entry->direction);

    amxc_llist_it_take(&(entry->it));

    if(entry->direction) {
        free(entry->direction);
    }
    if(entry->linkIDs) {
        free(entry->linkIDs);
    }
    free(entry);

    SAH_TRACEZ_OUT(ME);
    return status;
}
