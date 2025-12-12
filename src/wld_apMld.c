/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2022 SoftAtHome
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

#include "wld.h"
#include "wld_util.h"
#include "wld_accesspoint.h"
#include "wld_ssid.h"
#include "wld_radio.h"
#include "wld_assocdev.h"
#include "wld_apMld.h"
#include "wld_eventing.h"

#include "wld_nl80211.h"
#include "wld_ssid_nl80211_priv.h"
#include "wld_nl80211_types.h"

#define ME "apMld"

/**
 * Return whether all the BSSes in a given mldUnit are enabled.
 *
 * @param mldUnit: the mld unit of the apMld with which to match.
 *
 * @return
 * This will return true, if mldUnit >= 0 and if for every T_SSID known to the system, of with pSSID->mldUnit matches mldUnit, and, that pSSID is enabled
 * and the radio on which that pSSID is present is also enabled.
 *
 * This will return false otherwise.
 *
 */
bool wld_apMld_areAllBssEnabled(int32_t mldUnit) {
    if(mldUnit < 0) {
        return false;
    }

    T_Radio* pRad = NULL;
    wld_for_eachRad(pRad) {
        T_AccessPoint* tmpAp = NULL;
        wld_rad_forEachAp(tmpAp, pRad) {
            if(tmpAp == NULL) {
                continue;
            }

            if(tmpAp->pSSID == NULL) {
                continue;
            }

            if(tmpAp->pSSID->mldUnit != mldUnit) {
                continue;
            }
            if(pRad->enable == 0) {
                return false;
            }

            if(tmpAp->enable == 0) {
                return false;
            }
        }

        T_EndPoint* tmpEp = NULL;
        wld_rad_forEachEp(tmpEp, pRad) {
            if(tmpEp == NULL) {
                continue;
            }

            if(tmpEp->pSSID == NULL) {
                continue;
            }

            if(tmpEp->pSSID->mldUnit != mldUnit) {
                continue;
            }
            if(pRad->enable == 0) {
                return false;
            }

            if(tmpEp->enable == 0) {
                return false;
            }
        }
    }
    return true;
}

/*
 * @brief check whether one APMLD link have applicable and shared
 * ssid and security configurations (secMode, keypass) values
 * with the other links
 */
bool wld_apMld_hasSharedConnectionConf(T_AccessPoint* pAP) {
    ASSERTS_NOT_NULL(pAP, false, ME, "NULL");
    T_SSID* pSSID = pAP->pSSID;
    ASSERTS_NOT_NULL(pSSID, false, ME, "NULL");
    wld_mldLink_t* pLink = pSSID->pMldLink;
    if(!wld_mld_checkUsableLinkBasicConditions(pLink)) {
        return false;
    }

    uint32_t countUsable = 0;
    uint32_t countSharedConf = 0;
    wld_mldLink_t* pNgLink = NULL;
    wld_for_eachNeighMldLink(pNgLink, pLink) {
        if(!wld_mld_checkUsableLinkBasicConditions(pNgLink)) {
            continue;
        }
        countUsable++;
        T_SSID* pNgLinkSSID = wld_mld_getLinkSsid(pNgLink);
        if(swl_str_matches(pNgLinkSSID->SSID, pSSID->SSID) &&
           wld_ap_sec_checkSharedSecConfigs(pNgLinkSSID->AP_HOOK, pAP)) {
            countSharedConf++;
        }
    }
    SAH_TRACEZ_INFO(ME, "%s: countUsableLinks:%d countSharedConfLinks:%d",
                    pAP->alias, countUsable, countSharedConf);

    /*
     * APMLD links must have same SSID and valid shared security config (mode,psk,saePassPhrase)
     * in order to be usable.
     * otherwise, the link configs are misaligned, so the MLD is split into individual links.
     */
    if((countUsable > 0) && (countSharedConf > 0) &&
       (countUsable == countSharedConf)) {
        return true;
    }
    return false;
}

/**
 * @brief Update AffiliatedAP MLO statistics parameters in the Data Model.
 *
 * This helper function sets the Packets, Bytes, and Error counters
 * under the given AffiliatedAP object based on the provided MLO stats.
 *
 * @param obj   AffiliatedAP object in the Data Model.
 * @param stats Pointer to the collected MLO statistics structure.
 */
static void s_update_affAP_MloStats(amxd_object_t* const obj, wld_mloStats_t* stats) {
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "PacketsSent", stats->txPackets);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "PacketsReceived", stats->rxPackets);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "UnicastBytesSent", stats->txUbyte);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "UnicastBytesReceived", stats->rxUbyte);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "ErrorsSent", stats->txEbyte);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "MulticastBytesSent", stats->txMbyte);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "MulticastBytesReceived", stats->rxMbyte);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "BroadcastBytesSent", stats->txBbyte);
    SWLA_OBJECT_SET_PARAM_UINT32(obj, "BroadcastBytesReceived", stats->rxBbyte);
}

/**
 * @brief ORF callback to retrieve MLO statistics for an AffiliatedAP object.
 *
 * This function is invoked when reading parameters under
 * Device.WiFi.APMLD.{i}.AffiliatedAP.{i}. It collects per-link MLO
 * statistics via the driver hook and updates the DM object.
 *
 * @param object         Target AffiliatedAP object being read.
 * @param param          DM parameter being accessed.
 * @param reason         Action reason (must be read).
 * @param args           Optional input arguments.
 * @param action_retval  Action return value.
 * @param priv           Private context (unused).
 *
 * @return amxd_status_t
 *         - amxd_status_ok if handled successfully
 *         - amxd_status_function_not_implemented if not a read action
 *         - amxd_status_object_not_found if the parent link is missing
 */
amxd_status_t _wld_affAP_getMloStats_orf(amxd_object_t* const object,
                                         amxd_param_t* const param,
                                         amxd_action_t reason,
                                         const amxc_var_t* const args,
                                         amxc_var_t* const action_retval,
                                         void* priv) {
    SAH_TRACEZ_IN(ME);
    if(reason != action_object_read) {
        return amxd_status_function_not_implemented;
    }
    T_SSID* pSSID = (T_SSID*) amxd_object_get_parent(object)->priv;
    ASSERT_NOT_NULL(pSSID, amxd_status_object_not_found, ME, "AffiliatedAP object not found!");
    wld_mloStats_t mloStats;
    T_AccessPoint* pAP = pSSID->AP_HOOK;
    memset(&mloStats, 0, sizeof(wld_mloStats_t));
    if(pAP->pFA->mfn_wvap_getMloStats(pAP, &mloStats) >= SWL_RC_OK) {
        s_update_affAP_MloStats(object, &mloStats);
    }
    return amxd_action_object_read(object, param, reason, args, action_retval, priv);
}

static amxd_object_t* s_mldIdExists(int32_t mldId) {
    amxd_object_t* apMldTemplate = amxd_object_get(get_wld_object(), "APMLD");
    ASSERT_NOT_NULL(apMldTemplate, NULL, ME, "No template");
    amxd_object_for_each(instance, it, apMldTemplate) {
        amxd_object_t* object = amxc_llist_it_get_data(it, amxd_object_t, it);
        int32_t tmpMldId = amxd_object_get_int32_t(object, "MLDID", NULL);
        if(tmpMldId == mldId) {
            return object;
        }
    }
    return NULL;
}

static amxd_object_t* s_linkIdExists(amxd_object_t* affiliatedAPTemp, int16_t linkId) {
    amxd_object_for_each(instance, it, affiliatedAPTemp) {
        amxd_object_t* object = amxc_llist_it_get_data(it, amxd_object_t, it);
        int8_t tmpMldId = amxd_object_get_int8_t(object, "LinkID", NULL);
        if(tmpMldId == linkId) {
            return object;
        }
    }
    return NULL;
}

static bool s_isSSIDMLD(wld_mld_t* pMld, T_SSID* pSSID) {
    ASSERT_NOT_NULL(pMld, false, ME, "NULL");
    ASSERT_NOT_NULL(pSSID, false, ME, "NULL");
    wld_mldLink_t* pLink = NULL;
    amxc_llist_for_each(it, &pMld->links) {
        pLink = amxc_container_of(it, wld_mldLink_t, it);
        T_SSID* pLinkSSID = wld_mld_getLinkSsid(pLink);
        if((pLinkSSID == pSSID) && wld_ssid_hasValidMLDLinkID(pLinkSSID)) {
            return true;
        }
    }
    return false;
}

void s_flushMldParams(wld_mld_t* pMld) {
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    ASSERT_NOT_NULL(pMld->object, , ME, "No instance");

    amxd_trans_t trans;
    ASSERT_TRANSACTION_INIT(pMld->object, &trans, , ME, "trans init failure");
    amxd_trans_set_value(cstring_t, &trans, "MLDMACAddress", "");
    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, , ME, "Failed to update params");

    amxd_object_t* affiliatedAPTemp = amxd_object_get(pMld->object, "AffiliatedAP");
    ASSERTS_NOT_NULL(affiliatedAPTemp, , ME, "No template");
    amxd_object_for_each(instance, it, affiliatedAPTemp) {
        amxd_object_t* object = amxc_llist_it_get_data(it, amxd_object_t, it);
        swl_object_delInstWithTransOnLocalDm(object);
    }
}

static void s_clearDmParams(wld_mld_t* pMld) {
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    ASSERT_NOT_NULL(pMld->object, , ME, "No instance");

    s_flushMldParams(pMld);

    pMld->object->priv = NULL;
    pMld->object = NULL;
}

static swl_rc_ne s_updateDmParams(wld_mld_t* pMld) {
    ASSERT_NOT_NULL(pMld, SWL_RC_INVALID_PARAM, ME, "NULL");
    ASSERT_NOT_NULL(pMld->object, SWL_RC_ERROR, ME, "No instance");

    swl_macChar_t mldMacAddress;
    memset(&mldMacAddress, 0, sizeof(mldMacAddress));

    if(pMld->pPrimLink != NULL) {
        T_SSID* pPrimSSID = wld_mld_getLinkSsid(pMld->pPrimLink);
        if((pPrimSSID != NULL) && !swl_mac_binIsNull((swl_macBin_t*) pPrimSSID->MACAddress) && wld_ssid_hasValidMLDLinkID(pPrimSSID)) {
            SWL_MAC_BIN_TO_CHAR(&mldMacAddress, (swl_macBin_t*) pPrimSSID->MACAddress);
        }
    }

    if(swl_str_isEmpty(mldMacAddress.cMac)) {
        s_flushMldParams(pMld);
        return SWL_RC_OK;
    }

    amxd_trans_t trans;
    ASSERT_TRANSACTION_INIT(pMld->object, &trans, , ME, "trans init failure");
    amxd_trans_set_value(cstring_t, &trans, "MLDMACAddress", mldMacAddress.cMac);
    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, , ME, "Failed to update params");

    amxd_object_t* affiliatedAPTemp = amxd_object_get(pMld->object, "AffiliatedAP");
    ASSERT_NOT_NULL(affiliatedAPTemp, , ME, "No template");

    /* Flush AffiliatedAPs that are no longer part of the MLD */
    amxd_object_for_each(instance, it, affiliatedAPTemp) {
        amxd_object_t* object = amxc_llist_it_get_data(it, amxd_object_t, it);
        T_SSID* pSSID = object->priv;
        if((pSSID == NULL) || !s_isSSIDMLD(pMld, pSSID)) {
            swl_object_delInstWithTransOnLocalDm(object);
        }
    }

    /* Update all AffiliatedAPs */
    wld_mldLink_t* pLink = NULL;
    amxc_llist_for_each(it, &pMld->links) {
        pLink = amxc_container_of(it, wld_mldLink_t, it);
        T_SSID* pLinkSSID = wld_mld_getLinkSsid(pLink);
        if((pLinkSSID == NULL)
           || !wld_ssid_hasValidMLDLinkID(pLinkSSID)
           || swl_mac_binIsNull((swl_macBin_t*) pLinkSSID->BSSID)) {
            continue;
        }

        swl_macChar_t bssid;
        memset(&bssid, 0, sizeof(swl_macChar_t));
        SWL_MAC_BIN_TO_CHAR(&bssid, (swl_macBin_t*) pLinkSSID->BSSID);

        uint32_t newIndex = swla_object_getFirstAvailableIndex(affiliatedAPTemp);

        amxd_object_t* affiliatedApObj = s_linkIdExists(affiliatedAPTemp, pLinkSSID->mldLinkId);
        amxd_trans_t trans;
        if(affiliatedApObj == NULL) {
            ASSERT_TRANSACTION_INIT(affiliatedAPTemp, &trans, , ME, "trans init failure");
            amxd_trans_add_inst(&trans, newIndex, NULL);
        } else {
            ASSERT_TRANSACTION_INIT(affiliatedApObj, &trans, , ME, "trans init failure");
        }
        amxd_trans_set_value(int8_t, &trans, "LinkID", pLinkSSID->mldLinkId);
        amxd_trans_set_value(cstring_t, &trans, "BSSID", bssid.cMac);
        ASSERT_TRANSACTION_LOCAL_DM_END(&trans, , ME, "Failed to update params");

        if(affiliatedApObj == NULL) {
            affiliatedApObj = amxd_object_get_instance(affiliatedAPTemp, NULL, newIndex);
            ASSERT_NOT_NULL(affiliatedApObj, , ME, "NULL instance");
            affiliatedApObj->priv = pLinkSSID;
        }
    }

    return SWL_RC_OK;
}

static swl_rc_ne s_createDmInstance(wld_mld_t* pMld) {
    ASSERT_NOT_NULL(pMld, SWL_RC_INVALID_PARAM, ME, "NULL");
    amxd_object_t* apMldTemplate = amxd_object_get(get_wld_object(), "APMLD");
    ASSERT_NOT_NULL(apMldTemplate, SWL_RC_ERROR, ME, "No template");
    amxd_object_t* mldObject = s_mldIdExists(pMld->unit);

    //Reuse old instance
    if(mldObject != NULL) {
        pMld->object = mldObject;
        pMld->object->priv = pMld;
        wld_mld_getConfigFromObject(amxd_object_findf(mldObject, "APMLDConfig"), &pMld->Cfg);
        return SWL_RC_OK;
    }

    uint32_t newIndex = swla_object_getFirstAvailableIndex(apMldTemplate);

    amxd_trans_t trans;
    ASSERT_TRANSACTION_INIT(apMldTemplate, &trans, SWL_RC_ERROR, ME, "trans init failure");
    amxd_trans_add_inst(&trans, 0, NULL);
    amxd_trans_set_value(int32_t, &trans, "MLDID", pMld->unit);
    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, SWL_RC_ERROR, ME, "Failed to create instance");

    pMld->object = amxd_object_get_instance(apMldTemplate, NULL, newIndex);
    ASSERT_NOT_NULL(pMld->object, SWL_RC_ERROR, ME, "Failed to get instance");
    pMld->object->priv = pMld;

    SAH_TRACEZ_INFO(ME, "Created APMLD for mldUnit %d", pMld->unit);

    return SWL_RC_OK;
}

static void s_mldChange(wld_mldChange_t* event) {
    ASSERT_NOT_NULL(event, , ME, "NULL");
    SAH_TRACEZ_INFO(ME, "detect mld event %d mldtype %d unit %d", event->event, event->mldType, event->mldUnit);
    ASSERTI_EQUALS(event->mldType, WLD_SSID_TYPE_AP, , ME, "wrong mld type");
    T_SSID* pSSID = event->pEvtLinkSsid;
    ASSERT_NOT_NULL(pSSID, , ME, "No link ssid");
    T_Radio* pRad = pSSID->RADIO_PARENT;
    ASSERT_NOT_NULL(pRad, , ME, "No link radio");
    wld_mld_t* pMld = wld_mld_getMldByUnit(WLD_SSID_TYPE_AP, event->mldUnit);

    if(event->event == WLD_MLD_EVT_ADD) {

        s_createDmInstance(pMld);
        s_updateDmParams(pMld);
    } else if(event->event == WLD_MLD_EVT_UPDATE) {
        s_updateDmParams(pMld);
    } else if(event->event == WLD_MLD_EVT_DEL) {
        s_clearDmParams(pMld);
    }
}

/**
 * Update APMLD object
 */
void wld_apMld_update() {
    amxd_object_t* apMldObject = amxd_object_get(get_wld_object(), "APMLD");
    ASSERTS_NOT_NULL(apMldObject, , ME, "No template");
    amxd_object_for_each(instance, it, apMldObject) {
        amxd_object_t* object = amxc_llist_it_get_data(it, amxd_object_t, it);
        wld_mld_t* pMld = (wld_mld_t*) object->priv;
        s_updateDmParams(pMld);
    }
}

static wld_event_callback_t s_onMldChange = {
    .callback = (wld_event_callback_fun) s_mldChange,
};

void wld_apMld_init() {
    wld_event_add_callback(gWld_queue_mld_onChangeEvent, &s_onMldChange);
}

static void s_setEMLMREnabled_pwf(void* priv _UNUSED, amxd_object_t* object, amxd_param_t* param _UNUSED, const amxc_var_t* const newValue) {
    amxd_object_t* mldObj = amxd_object_get_parent(object);
    ASSERTS_NOT_NULL(mldObj, , ME, "NULL");
    wld_mld_t* pMld = (wld_mld_t*) mldObj->priv;
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    swl_trl_e newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
    pMld->Cfg.emlmrEnable = newEnable;
}

static void s_setEMLSREnabled_pwf(void* priv _UNUSED, amxd_object_t* object, amxd_param_t* param _UNUSED, const amxc_var_t* const newValue) {
    amxd_object_t* mldObj = amxd_object_get_parent(object);
    ASSERTS_NOT_NULL(mldObj, , ME, "NULL");
    wld_mld_t* pMld = (wld_mld_t*) mldObj->priv;
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    swl_trl_e newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
    pMld->Cfg.emlsrEnable = newEnable;
}

static void s_setSTREnabled_pwf(void* priv _UNUSED, amxd_object_t* object, amxd_param_t* param _UNUSED, const amxc_var_t* const newValue) {
    amxd_object_t* mldObj = amxd_object_get_parent(object);
    ASSERTS_NOT_NULL(mldObj, , ME, "NULL");
    wld_mld_t* pMld = (wld_mld_t*) mldObj->priv;
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    swl_trl_e newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
    pMld->Cfg.strEnable = newEnable;
}

static void s_setNSTREnabled_pwf(void* priv _UNUSED, amxd_object_t* object, amxd_param_t* param _UNUSED, const amxc_var_t* const newValue) {
    amxd_object_t* mldObj = amxd_object_get_parent(object);
    ASSERTS_NOT_NULL(mldObj, , ME, "NULL");
    wld_mld_t* pMld = (wld_mld_t*) mldObj->priv;
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    swl_trl_e newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
    pMld->Cfg.nstrEnable = newEnable;
}

SWLA_DM_HDLRS(sbAPMLDCfgHdlrs,
              ARR(
                  SWLA_DM_PARAM_HDLR("EMLMREnabled", s_setEMLMREnabled_pwf),
                  SWLA_DM_PARAM_HDLR("EMLSREnabled", s_setEMLSREnabled_pwf),
                  SWLA_DM_PARAM_HDLR("STREnabled", s_setSTREnabled_pwf),
                  SWLA_DM_PARAM_HDLR("NSTREnabled", s_setNSTREnabled_pwf),
                  ));

void _wld_apMld_setConf_ocf(const char* const sig_name,
                            const amxc_var_t* const data,
                            void* const priv) {
    swla_dm_procObjEvtOfLocalDm(&sbAPMLDCfgHdlrs, sig_name, data, priv);
}
