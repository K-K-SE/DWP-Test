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
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <debug/sahtrace.h>
#include <assert.h>

#include "wld.h"
#include "wld_apMld.h"
#include "wld_util.h"
#include "Utils/wld_autoCommitMgr.h"
#include "swl/swl_assert.h"
#include "swl/swl_string.h"

#define ME "apTtlm"

#define MAX_TID_VALUE 7
#define MIN_TID_VALUE 0


static amxd_status_t s_validateTID(uint32_t tid) {
    if(tid > MAX_TID_VALUE) {
        SAH_TRACEZ_ERROR(ME, "Invalid TID: %u, TID must be between 0 and 7", tid);
        return amxd_status_invalid_value;
    }
    return amxd_status_ok;
}

static amxd_status_t s_validateDirection(const char* direction) {
    if(swl_str_isEmpty(direction)) {
        SAH_TRACEZ_ERROR(ME, "Direction is NULL or empty");
        return amxd_status_invalid_value;
    } else if(!swl_str_matches(direction, "Uplink") &&
              !swl_str_matches(direction, "Downlink")) {
        SAH_TRACEZ_ERROR(ME, "Invalid Direction: %s", direction);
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

static wld_tidLinkMap_t* s_getTIDLinkMap(amxd_object_t* templateObj, uint32_t tid, const char* direction, amxd_object_t* optExclObj) {
    ASSERTS_NOT_NULL(templateObj, NULL, ME, "NULL");
    amxd_object_for_each(instance, it, templateObj) {
        amxd_object_t* tidLinkMapObj = amxc_container_of(it, amxd_object_t, it);
        if(optExclObj == tidLinkMapObj) {
            continue;
        }
        uint32_t entryTID = amxd_object_get_uint32_t(tidLinkMapObj, "TID", NULL);
        char* entryDirection = amxd_object_get_cstring_t(tidLinkMapObj, "Direction", NULL);
        bool match = (entryTID == tid) && swl_str_matchesIgnoreCase(entryDirection, direction);
        free(entryDirection);
        if(match) {
            return tidLinkMapObj->priv;
        }
    }
    return NULL;
}

static uint32_t s_countTIDLinkMapInstances(amxd_object_t* templateObj, amxd_object_t* optExclObj) {
    uint32_t count = 0;

    ASSERTS_NOT_NULL(templateObj, 0, ME, "NULL Template");

    amxd_object_for_each(instance, it, templateObj) {
        amxd_object_t* tidLinkMapObj = amxc_container_of(it, amxd_object_t, it);

        if(optExclObj == tidLinkMapObj) {
            continue;
        }

        count++;
    }

    return count;

}

static uint8_t s_parseTIDLinkMapCapability(const char* capStr) {
    if(capStr == NULL) {
        return 0;
    }

    if(strstr(capStr, "Not Supported")) {
        return 0;
    } else if(strstr(capStr, "All-to-Same")) {
        return 1;
    } else if(strstr(capStr, "Reserved")) {
        return 2;
    } else if(strstr(capStr, "Per-TID")) {
        return 3;
    }

    return 0;
}

amxd_status_t _wld_apMld_validateTIDLinkMap_ovf(amxd_object_t* object,
                                                amxd_param_t* param _UNUSED,
                                                amxd_action_t reason _UNUSED,
                                                const amxc_var_t* const args _UNUSED,
                                                amxc_var_t* const retval _UNUSED,
                                                void* priv _UNUSED) {
    SAH_TRACEZ_IN(ME);
    amxd_status_t status = amxd_status_unknown_error;
    ASSERTS_EQUALS(amxd_object_get_type(object), amxd_object_instance, amxd_status_ok, ME, "Not instance");

    uint32_t* linkIds = NULL;
    size_t linkIdsCount = 0;

    amxc_var_t params;
    amxc_var_init(&params);
    amxc_var_set_type(&params, AMXC_VAR_ID_HTABLE);
    swla_object_paramsToMap(&params, object);

    uint32_t tid = GET_UINT32(&params, "TID");
    const char* direction = GET_CHAR(&params, "Direction");
    const char* linkIdCsv = GET_CHAR(&params, "LinkID");
    bool enable = GET_BOOL(&params, "Enable");

    amxd_object_t* parentObj = amxd_object_get_parent(amxd_object_get_parent(object));
    wld_mld_t* pMld = parentObj->priv;
    ASSERT_NOT_NULL(pMld, amxd_status_unknown_error, ME, "No apMld ctx");

    ASSERT_NOT_NULL(pMld->pPrimLink, amxd_status_unknown_error, ME, "No primary link");
    T_Radio* pRadio = pMld->pPrimLink->pSSID->RADIO_PARENT;
    ASSERT_NOT_NULL(pRadio, amxd_status_unknown_error, ME, "No Radio ctx");


    uint8_t capability = s_parseTIDLinkMapCapability(pRadio->cap.tidLinkMapCapability);

    SAH_TRACEZ_INFO(ME, "Validating TIDLinkMap entry: TID=%u Dir=%s Enable=%d Capability=%u", tid, direction, enable, capability);

    if(capability == 0) {
        SAH_TRACEZ_ERROR(ME, "TTLM not supported by hardware");
        status = amxd_status_not_supported;
        goto exit;
    }

    if(capability == 2) {
        SAH_TRACEZ_ERROR(ME, "Reserved");
    }

    if(capability == 1) {
        amxd_object_t* tidLinkMapTemplate = amxd_object_get_parent(object);

        uint32_t otherCount = s_countTIDLinkMapInstances(tidLinkMapTemplate, object);

        if(otherCount >= 1) {
            SAH_TRACEZ_ERROR(ME, "Only one TIDLinkMap entry allowed");
            status = amxd_status_invalid_action;
            goto exit;
        }

        SAH_TRACEZ_WARNING(ME, "TID & Direction parameter will be ignored, LinkID will apply to all TIDs in Both directions");

    }

    if(capability == 3) {
        amxd_object_t* tidLinkMapTemplate = amxd_object_get_parent(object);
        wld_tidLinkMap_t* existingEntry = s_getTIDLinkMap(tidLinkMapTemplate, tid, direction, object);
        if(existingEntry != NULL) {
            SAH_TRACEZ_ERROR(ME, "Same TID (%u) and Direction (%s) combination already exists.", tid, direction);
            status = amxd_status_invalid_action;
            goto exit;
        }
    }

    status = s_parseLinkIDs(linkIdCsv, &linkIds, &linkIdsCount);
    if(status != amxd_status_ok) {
        goto exit;
    }

    status = s_validateLinkIDsExist(pMld, linkIds, linkIdsCount);
    if(status != amxd_status_ok) {
        goto exit;
    }

exit:
    if(linkIds != NULL) {
        free(linkIds);
    }
    amxc_var_clean(&params);
    SAH_TRACEZ_OUT(ME);
    return status;
}

static uint16_t s_linkIdsToBitMap(uint32_t* linkIDs, size_t count) {
    uint16_t bitMap = 0;

    for(size_t i = 0; i < count; i++) {
        if(linkIDs[i] < 16) {
            bitMap |= (1 << linkIDs[i]);
        }
    }

    return bitMap;
}

static uint16_t s_getAvailableLinksBitMap(wld_mld_t* pMld) {
    uint16_t available = 0;

    ASSERT_NOT_NULL(pMld, 0, ME, "NULL");

    amxc_llist_for_each(it, &pMld->links) {
        wld_mldLink_t* link = amxc_llist_it_get_data(it, wld_mldLink_t, it);

        if(link && (link->linkId >= 0) && (link->linkId < 16)) {
            available |= (1 << link->linkId);
        }
    }

    SAH_TRACEZ_INFO(ME, "Available links bitmap: 0x%04x", available);
    return available;
}

static int s_pushTIDLinkMapToDriver(wld_mld_t* pMld) {
    SAH_TRACEZ_IN(ME);

    ASSERTS_NOT_NULL(pMld, -1, ME, "NULL MLD");
    ASSERTS_NOT_NULL(pMld->pPrimLink, -1, ME, "NULL Primary Link");

    T_Radio* pRadio = pMld->pPrimLink->pSSID->RADIO_PARENT;
    ASSERT_NOT_NULL(pRadio, -1, ME, "No Radio ctx");

    uint8_t capability = s_parseTIDLinkMapCapability(pRadio->cap.tidLinkMapCapability);

    if(capability == 0) {
        SAH_TRACEZ_WARNING(ME, "TTLM not supported by hardware");
    }

    if(capability == 2) {
        SAH_TRACEZ_WARNING(ME, "TTLM Reserved");
    }

    T_AccessPoint* pAP = pMld->pPrimLink->pSSID->AP_HOOK;

    if(!wld_wpaCtrlInterface_isReady(pAP->wpaCtrlInterface)) {
        SAH_TRACEZ_ERROR(ME, "wpa ctrl intf not ready for %s", pAP->alias);
    }

    uint16_t availableLinks = s_getAvailableLinksBitMap(pMld);
    if(availableLinks == 0) {
        SAH_TRACEZ_WARNING(ME, "No links available in MLD");
        return -1;
    }

    SAH_TRACEZ_INFO(ME, "Avaialable links bitmap: 0x%04", availableLinks);

    if(capability == 1) {

        SAH_TRACEZ_INFO(ME, "ALL TID's will be mapped to the same link set in both directions");

        wld_tidLinkMap_t* entry = NULL;
        uint32_t totalEntries = 0;

        amxc_llist_for_each(it, &pMld->tidLinkMapList) {
            wld_tidLinkMap_t* tidLinkMapEntry = amxc_llist_it_get_data(it, wld_tidLinkMap_t, it);
            totalEntries++;

            if(tidLinkMapEntry->enable) {
                entry = tidLinkMapEntry;
                SAH_TRACEZ_INFO(ME, "Found enabled entry");
                break;
            }
        }

        if(entry == NULL) {
            SAH_TRACEZ_WARNING(ME, "No enabled TIDLinkMap entries found, TTLM will not be applied");
            SAH_TRACEZ_OUT(ME);
            return 0;
        }

        if((entry->linkIDCount == 0) || !entry->linkIDs) {
            SAH_TRACEZ_ERROR(ME, "Enabled entry has no LinkIDs configured");
            SAH_TRACEZ_OUT(ME);
            return -1;
        }

        uint16_t configuredBitMap = s_linkIdsToBitMap(entry->linkIDs, entry->linkIDCount);

        SAH_TRACEZ_INFO(ME, "Entry: TID=%u Direction=%s LinkIDs=0x%04x Enable=%d", entry->tid, entry->direction ? entry->direction : "NULL", configuredBitMap, entry->enable);

        uint16_t validBitMap = configuredBitMap & availableLinks;

        if(validBitMap == 0) {
            SAH_TRACEZ_ERROR(ME, "No valid links");
            SAH_TRACEZ_OUT(ME);
            return -1;
        }

        if(validBitMap != configuredBitMap) {
            SAH_TRACEZ_INFO(ME,
                            "TID %u %s: Some links not available (configured=0x%04x, available=0x%04x, using=0x%04x)",
                            entry->tid, entry->direction,
                            configuredBitMap, availableLinks, validBitMap);
        }
        swl_rc_ne rc = pAP->pFA->mfn_wvap_advertised_ttlm(pAP, validBitMap, 100, 300, 1);
    }
    SAH_TRACEZ_OUT(ME);
    return 0;
}

static void s_addTIDLinkMap_oaf(void* priv _UNUSED, amxd_object_t* object, const amxc_var_t* const intialParamValues _UNUSED) {
    SAH_TRACEZ_IN(ME);

    amxd_object_t* parentObj = amxd_object_get_parent(amxd_object_get_parent(object));
    wld_mld_t* pMld = (wld_mld_t*) parentObj->priv;
    ASSERT_NOT_NULL(pMld, , ME, "No APMLD ctx found");

    SAH_TRACEZ_INFO(ME, "Adding TIDLinkMap Insatnace");
    wld_tidLinkMap_t* newTIDLinkMap = calloc(1, sizeof(wld_tidLinkMap_t));
    ASSERTS_NOT_NULL(newTIDLinkMap, , ME, "NULL");

    amxc_llist_it_init(&newTIDLinkMap->it);
    amxc_llist_append(&pMld->tidLinkMapList, &newTIDLinkMap->it);
    newTIDLinkMap->obj = object;
    object->priv = newTIDLinkMap;

    SAH_TRACEZ_OUT(ME);
}

static void s_setTIDLinkMapConf_ocf(void* priv _UNUSED, amxd_object_t* object, const amxc_var_t* const newParamValues) {
    SAH_TRACEZ_IN(ME);

    wld_tidLinkMap_t* tidLinkMap = object->priv;
    ASSERT_NOT_NULL(tidLinkMap, , ME, "NULL");

    amxc_var_for_each(newValue, newParamValues) {
        char* valStr = NULL;
        const char* pname = amxc_var_key(newValue);
        if(swl_str_matches(pname, "TID")) {
            tidLinkMap->tid = amxc_var_dyncast(uint32_t, newValue);
            SAH_TRACEZ_INFO(ME, "set TID = %u", tidLinkMap->tid);
        } else if(swl_str_matches(pname, "Direction")) {
            valStr = amxc_var_dyncast(cstring_t, newValue);
            tidLinkMap->direction = strdup(valStr);
            SAH_TRACEZ_INFO(ME, "set Direction = %s", tidLinkMap->direction);
        } else if(swl_str_matches(pname, "LinkID")) {
            valStr = amxc_var_dyncast(cstring_t, newValue);
            if(tidLinkMap->linkIDs) {
                free(tidLinkMap->linkIDs);
                tidLinkMap->linkIDs = NULL;
            }
            s_parseLinkIDs(valStr, &tidLinkMap->linkIDs, &tidLinkMap->linkIDCount);
            for(size_t i = 0; i < tidLinkMap->linkIDCount; ++i) {
                SAH_TRACEZ_INFO(ME, "LinkID[%zu]: %u", i, tidLinkMap->linkIDs[i]);
            }
            SAH_TRACEZ_INFO(ME, "LinkID count = %zu", tidLinkMap->linkIDCount);
        } else if(swl_str_matches(pname, "Enable")) {
            tidLinkMap->enable = amxc_var_dyncast(bool, newValue);
            SAH_TRACEZ_INFO(ME, "set Enable = %d", tidLinkMap->enable);
        } else {
            continue;
        }
        free(valStr);
    }

    amxd_object_t* parentObj = amxd_object_get_parent(amxd_object_get_parent(object));
    wld_mld_t* pMld = (wld_mld_t*) parentObj->priv;

    if(pMld != NULL) {
        SAH_TRACEZ_INFO(ME, "Configuration changed, pushing to driver");
        s_pushTIDLinkMapToDriver(pMld);
    }

    SAH_TRACEZ_OUT(ME);
}

SWLA_DM_HDLRS(sApMldTIDLinkMapDmHdlrs,
              ARR(),
              .instAddedCb = s_addTIDLinkMap_oaf,
              .objChangedCb = s_setTIDLinkMapConf_ocf,
              );

void _wld_apMld_setTIDLinkMap_ocf(const char* const sig_name,
                                  const amxc_var_t* const data,
                                  void* const priv) {
    swla_dm_procObjEvtOfLocalDm(&sApMldTIDLinkMapDmHdlrs, sig_name, data, priv);
}

static void s_cleanupTIDLinkMapEntry(wld_tidLinkMap_t* pEntry) {
    SAH_TRACEZ_IN(ME);

    ASSERTS_NOT_NULL(pEntry, , ME, "NULL Entry");
    SAH_TRACEZ_INFO(ME, "Cleanup TIDLinkMap: TID=%u Direction=%s", pEntry->tid, pEntry->direction);

    amxc_llist_it_take(&pEntry->it);

    if(pEntry->direction) {
        free(pEntry->direction);
    }
    if(pEntry->linkIDs) {
        free(pEntry->linkIDs);
    }
    free(pEntry);

    SAH_TRACEZ_OUT(ME);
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

    wld_tidLinkMap_t* pEntry = (wld_tidLinkMap_t*) object->priv;
    object->priv = NULL;
    ASSERT_NOT_NULL(pEntry, status, ME, "No internal TIDLinkMap context found for the instance");

    amxd_object_t* tidLinkMapTemplate = amxd_object_get_parent(object);
    amxd_object_t* pMldInstance = amxd_object_get_parent(tidLinkMapTemplate);
    wld_mld_t* pMld = (wld_mld_t*) pMldInstance->priv;

    SAH_TRACEZ_WARNING(ME, "Deleting TIDLinkMap entry: TID=%u Direction=%s", pEntry->tid, pEntry->direction);

    s_cleanupTIDLinkMapEntry(pEntry);

    if(pMld != NULL) {
        SAH_TRACEZ_INFO(ME, "Entry Deleted, re-pushing remaining entries");
        s_pushTIDLinkMapToDriver(pMld);
    }

    SAH_TRACEZ_OUT(ME);
    return status;
}

amxd_status_t _addTIDLinkMap(amxd_object_t* object,
                             amxd_function_t* func _UNUSED,
                             amxc_var_t* args,
                             amxc_var_t* ret _UNUSED) {
    SAH_TRACEZ_IN(ME);
    amxd_status_t status = amxd_status_unknown_error;
    uint32_t* linkIds = NULL;
    size_t linkIdsCount = 0;

    uint32_t tid = GET_UINT32(args, "tid");
    const char* direction = GET_CHAR(args, "direction");
    const char* linkIdCsv = GET_CHAR(args, "linkId");
    bool enable = GET_BOOL(args, "enable");

    wld_mld_t* pMld = object->priv;
    if(pMld == NULL) {
        SAH_TRACEZ_ERROR(ME, "No apMld context");
        status = amxd_status_unknown_error;
        goto exit;
    }

    ASSERT_NOT_NULL(pMld->pPrimLink, amxd_status_unknown_error, ME, "No primary link");
    T_Radio* pRadio = pMld->pPrimLink->pSSID->RADIO_PARENT;
    ASSERT_NOT_NULL(pRadio, amxd_status_unknown_error, ME, "No Radio ctx");

    uint8_t capability = s_parseTIDLinkMapCapability(pRadio->cap.tidLinkMapCapability);

    SAH_TRACEZ_INFO(ME, "addTIDLinkMap: TID=%u Dir=%s Enable=%d Capability=%u", tid, direction, enable, capability);

    if(capability == 0) {
        SAH_TRACEZ_ERROR(ME, "TTLM not supported by hardware");
        status = amxd_status_not_supported;
        goto exit;
    }

    if(capability == 2) {
        SAH_TRACEZ_ERROR(ME, "Reserved");
    }

    amxd_object_t* templateObj = amxd_object_findf(object, "TIDLinkMap");

    if(capability == 1) {
        uint32_t existingCount = s_countTIDLinkMapInstances(templateObj, NULL);

        if(existingCount >= 1) {
            SAH_TRACEZ_ERROR(ME, "Only One TIDLinkMap entry allowed, Delete existing entry or modify it");
            status = amxd_status_invalid_action;
            goto exit;
        }

        SAH_TRACEZ_INFO(ME, "Creating single TIDLinkMap entry");

    }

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

    status = s_validateLinkIDsExist(pMld, linkIds, linkIdsCount);
    if(status != amxd_status_ok) {
        goto exit;
    }

    wld_tidLinkMap_t* tidLinkMap = NULL;
    if(capability == 3) {
        tidLinkMap = s_getTIDLinkMap(templateObj, tid, direction, NULL);
    }

    amxd_trans_t trans;
    if(tidLinkMap != NULL) {
        SAH_TRACEZ_INFO(ME, "TIDLinkMap with tid[%u]/direction[%s] found", tid, direction);
        status = swl_object_prepareTransaction(&trans, tidLinkMap->obj);
        if(status != amxd_status_ok) {
            goto exit;
        }
    } else {
        SAH_TRACEZ_INFO(ME, "Create new TIDLinkMap with tid[%u]/direction[%s]", tid, direction);
        status = swl_object_prepareTransaction(&trans, templateObj);
        if(status != amxd_status_ok) {
            goto exit;
        }
        amxd_trans_add_inst(&trans, 0, NULL);
        amxd_trans_set_value(uint32_t, &trans, "TID", tid);
        amxd_trans_set_value(cstring_t, &trans, "Direction", direction);
    }
    amxd_trans_set_value(cstring_t, &trans, "LinkID", linkIdCsv);
    amxd_trans_set_value(bool, &trans, "Enable", enable);
    status = swl_object_finalizeTransactionOnLocalDm(&trans);
    if(status != amxd_status_ok) {
        goto exit;
    }

    status = amxd_status_ok;

exit:
    if(linkIds != NULL) {
        free(linkIds);
    }
    SAH_TRACEZ_OUT(ME);
    return status;
}

amxd_status_t _delTIDLinkMap(amxd_object_t* obj,
                             amxd_function_t* func _UNUSED,
                             amxc_var_t* args,
                             amxc_var_t* ret _UNUSED) {
    SAH_TRACEZ_IN(ME);

    amxd_status_t status = amxd_status_unknown_error;
    wld_mld_t* apMld = obj->priv;
    ASSERT_NOT_NULL(apMld, status, ME, "No APMLD ctx found");
    uint32_t tid = GET_UINT32(args, "tid");
    const char* direction = GET_CHAR(args, "direction");

    status = s_validateTID(tid);
    if(status != amxd_status_ok) {
        return status;
    }

    status = s_validateDirection(direction);
    if(status != amxd_status_ok) {
        return status;
    }

    amxd_object_t* templateObj = amxd_object_findf(obj, "TIDLinkMap");
    wld_tidLinkMap_t* tidLinkMap = s_getTIDLinkMap(templateObj, tid, direction, NULL);

    if(tidLinkMap == NULL) {
        SAH_TRACEZ_INFO(ME, "No exisitng TIDLinkMap with TID(%u)/Direction(%s)", tid, direction);
        status = amxd_status_ok;
    } else {
        status = swl_object_delInstWithTransOnLocalDm(tidLinkMap->obj);
    }

    SAH_TRACEZ_OUT(ME);
    return status;
}
