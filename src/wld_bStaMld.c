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

#include "wld_bStaMld.h"
#include "wld_mld.h"
#include "wld_ssid.h"
#include "wld_endpoint.h"
#include "wld_radio.h"
#include "wld_util.h"
#include <debug/sahtrace.h>

#define ME "bStaMld"

extern wld_mld_t* wld_mld_getMldByUnit(wld_ssidType_e mldType, int32_t mldUnit);

static amxd_object_t* bSTAMLDtemplate = NULL;

wld_mld_t* wld_bStaMld_fromObj(amxd_object_t* mldObj) {
    ASSERTS_EQUALS(amxd_object_get_type(mldObj), amxd_object_instance, NULL, ME, "Not instance");
    amxd_object_t* parentObj = amxd_object_get_parent(mldObj);
    ASSERT_EQUALS(get_wld_object(), amxd_object_get_parent(parentObj), NULL, ME, "wrong location");
    const char* parentName = amxd_object_get_name(parentObj, AMXD_OBJECT_NAMED);
    ASSERT_TRUE(swl_str_matches(parentName, "bSTAMLD"), NULL, ME, "invalid parent obj(%s)", parentName);
    wld_mld_t* pMld = (wld_mld_t*) mldObj->priv;
    ASSERTS_TRUE(pMld, NULL, ME, "NULL");
    return pMld;
}

static swl_rc_ne s_createDmInstance(wld_mld_t* pMld) {
    ASSERTS_NOT_NULL(pMld, SWL_RC_INVALID_PARAM, ME, "NULL");
    ASSERTS_NOT_NULL(bSTAMLDtemplate, SWL_RC_ERROR, ME, "No template");
    ASSERTI_NULL(pMld->pBus, SWL_RC_ERROR, ME, "Instance exists");

    uint32_t newIndex = pMld->unit + 1;

    amxd_trans_t trans;
    ASSERT_TRANSACTION_INIT(bSTAMLDtemplate, &trans, SWL_RC_ERROR, ME, "trans init failure");
    amxd_trans_add_inst(&trans, newIndex, NULL);
    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, SWL_RC_ERROR, ME, "Failed to create instance");

    pMld->pBus = amxd_object_get_instance(bSTAMLDtemplate, NULL, newIndex);
    ASSERT_NOT_NULL(pMld->pBus, SWL_RC_ERROR, ME, "Failed to get instance");

    ASSERT_TRANSACTION_INIT(pMld->pBus, &trans, SWL_RC_ERROR, ME, "trans init failure");
    amxd_trans_set_value(int32_t, &trans, "MLDID", pMld->unit);
    amxd_trans_set_value(cstring_t, &trans, "MLDMACAddress", "");
    amxd_trans_set_value(cstring_t, &trans, "BSSID", "");
    amxd_trans_set_value(cstring_t, &trans, "AffiliatedbSTAList", "");

    amxd_object_t* pCfg = amxd_object_get(pMld->pBus, "bSTAMLDConfig");
    if(pCfg) {
        amxd_trans_select_object(&trans, pCfg);
        amxd_trans_set_value(bool, &trans, "EMLMREnabled", false);
        amxd_trans_set_value(bool, &trans, "EMLSREnabled", false);
        amxd_trans_set_value(bool, &trans, "STREnabled", false);
        amxd_trans_set_value(bool, &trans, "NSTREnabled", false);
    }

    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, SWL_RC_ERROR, ME, "Failed to set params");

    SAH_TRACEZ_INFO(ME, "Created bSTAMLD.%d for mldunit %d", newIndex, pMld->unit);
    return SWL_RC_OK;
}

static swl_rc_ne s_updateDmParams(wld_mld_t* pMld) {
    ASSERTS_NOT_NULL(pMld, SWL_RC_INVALID_PARAM, ME, "NULL");
    ASSERTS_NOT_NULL(pMld->pBus, SWL_RC_ERROR, ME, "No instance");

    char mldMacAddress[32] = "";
    char bssid[32] = "";
    char affiliatedbSTAList[1024] = "";

    if(pMld->pPrimLink) {
        T_SSID* pPrimSSID = wld_mld_getLinkSsid(pMld->pPrimLink);
        if(pPrimSSID && !swl_mac_binIsNull((swl_macBin_t*) pPrimSSID->MACAddress) && wld_ssid_hasValidMLDLinkID(pPrimSSID)) {

            snprintf(mldMacAddress, sizeof(mldMacAddress), "%02X:%02X:%02X:%02X:%02X:%02X",
                     pPrimSSID->MACAddress[0], pPrimSSID->MACAddress[1],
                     pPrimSSID->MACAddress[2], pPrimSSID->MACAddress[3],
                     pPrimSSID->MACAddress[4], pPrimSSID->MACAddress[5]);

            snprintf(bssid, sizeof(bssid), "%02X:%02X:%02X:%02X:%02X:%02X",
                     pPrimSSID->BSSID[0], pPrimSSID->BSSID[1],
                     pPrimSSID->BSSID[2], pPrimSSID->BSSID[3],
                     pPrimSSID->BSSID[4], pPrimSSID->BSSID[5]);
        }
    }

    bool first = true;
    wld_mldLink_t* pLink = NULL;
    amxc_llist_for_each(it, &pMld->links) {
        pLink = amxc_container_of(it, wld_mldLink_t, it);
        T_SSID* pLinkSSID = wld_mld_getLinkSsid(pLink);

        if(pLinkSSID && wld_ssid_hasValidMLDLinkID(pLinkSSID) &&
           !swl_mac_binIsNull((swl_macBin_t*) pLinkSSID->MACAddress)) {

            size_t len = strlen(affiliatedbSTAList);
            if(len + 20 >= sizeof(affiliatedbSTAList)) {
                SAH_TRACEZ_WARNING(ME, "AffiliatedbSTAList Buffer Full");
                break;
            }

            if(!first) {
                strcat(affiliatedbSTAList, ",");
            }

            len = strlen(affiliatedbSTAList);
            snprintf(affiliatedbSTAList + len, sizeof(affiliatedbSTAList), "%02X:%02X:%02X:%02X:%02X:%02X",
                     pLinkSSID->MACAddress[0], pLinkSSID->MACAddress[1],
                     pLinkSSID->MACAddress[2], pLinkSSID->MACAddress[3],
                     pLinkSSID->MACAddress[4], pLinkSSID->MACAddress[5]);

            first = false;
        }
    }

    amxd_trans_t trans;
    ASSERT_TRANSACTION_INIT(pMld->pBus, &trans, SWL_RC_ERROR, ME, "trans init failure");
    amxd_trans_set_value(cstring_t, &trans, "MLDMACAddress", mldMacAddress);
    amxd_trans_set_value(cstring_t, &trans, "BSSID", mldMacAddress);
    amxd_trans_set_value(cstring_t, &trans, "AffiliatedbSTAList", affiliatedbSTAList);
    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, SWL_RC_ERROR, ME, "Failed to update params");
    SAH_TRACEZ_INFO(ME, "Updated unit %d: MLDMACAddress = %s, BSSID = %s, AffiliatedbSTAList = %s",
                    pMld->unit, mldMacAddress[0] ? mldMacAddress : "empty",
                    bssid[0] ? bssid : "empty", affiliatedbSTAList[0] ? "populated" : "empty");
    return SWL_RC_OK;
}

swl_rc_ne wld_bStaMld_createInstance(int32_t mldUnit) {
    wld_mld_t* pMld = wld_mld_getMldByUnit(WLD_SSID_TYPE_EP, mldUnit);
    ASSERTS_NOT_NULL(pMld, SWL_RC_ERROR, ME, "MLD %d not found", mldUnit);

    if(pMld->pBus) {
        SAH_TRACEZ_INFO(ME, "Instance already exists for unit %d", mldUnit);
        return SWL_RC_OK;
    }

    return s_createDmInstance(pMld);
}

swl_rc_ne wld_bStaMld_updateDmParams(int32_t mldUnit) {
    wld_mld_t* pMld = wld_mld_getMldByUnit(WLD_SSID_TYPE_EP, mldUnit);
    ASSERTS_NOT_NULL(pMld, SWL_RC_ERROR, ME, "MLD %d not found", mldUnit);

    if(!pMld->pBus) {
        SAH_TRACEZ_WARNING(ME, "No Instance for unit %d", mldUnit);
        return SWL_RC_ERROR;
    }

    return s_updateDmParams(pMld);
}

swl_rc_ne wld_bStaMld_clearDmParams(int32_t mldUnit) {
    wld_mld_t* pMld = wld_mld_getMldByUnit(WLD_SSID_TYPE_EP, mldUnit);
    ASSERTS_NOT_NULL(pMld, SWL_RC_ERROR, ME, "MLD %d not found", mldUnit);

    if(!pMld->pBus) {
        SAH_TRACEZ_WARNING(ME, "No Instance for unit %d", mldUnit);
        return SWL_RC_ERROR;
    }

    amxd_trans_t trans;
    ASSERT_TRANSACTION_INIT(pMld->pBus, &trans, SWL_RC_ERROR, ME, "trans init failure");
    amxd_trans_set_value(cstring_t, &trans, "MLDMACAddress", "");
    amxd_trans_set_value(cstring_t, &trans, "BSSID", "");
    amxd_trans_set_value(cstring_t, &trans, "AffiliatedbSTAList", "");
    ASSERT_TRANSACTION_LOCAL_DM_END(&trans, SWL_RC_ERROR, ME, "trans apply");

    SAH_TRACEZ_INFO(ME, "Cleared params for unit %d", mldUnit);
    return SWL_RC_OK;
}

swl_rc_ne wld_bStaMld_init(amxd_object_t* pWifiObj) {
    ASSERTS_NOT_NULL(pWifiObj, SWL_RC_INVALID_PARAM, ME, "NULL");
    bSTAMLDtemplate = amxd_object_get(pWifiObj, "bSTAMLD");
    ASSERT_NOT_NULL(bSTAMLDtemplate, SWL_RC_ERROR, ME, "bSTAMLD template not found");
    SAH_TRACEZ_INFO(ME, "bSTAMLD manager initialized");
    return SWL_RC_OK;
}

swl_rc_ne wld_bStaMld_deinit(void) {
    bSTAMLDtemplate = NULL;
    SAH_TRACEZ_INFO(ME, "bSTAMLD manager deinitialized");
    return SWL_RC_OK;
}

static void s_setbSTAMLDConfig_ocf(void* priv _UNUSED, amxd_object_t* object, const amxc_var_t* const newParamValues _UNUSED) {
    wld_mld_t* pMld = wld_bStaMld_fromObj(amxd_object_get_parent(object));
    ASSERT_NOT_NULL(pMld, , ME, "NULL");
    SAH_TRACEZ_IN(ME);
    amxc_var_for_each(newValue, newParamValues) {
        char* valStr = NULL;
        const char* pname = amxc_var_key(newValue);
        int8_t newEnable;
        if(swl_str_matches(pname, "EMLMREnabled")) {
            newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
            SAH_TRACEZ_INFO(ME, "%d: EMLMREnable oldValue:%d newValue:%d", pMld->unit, pMld->bStaMldCfg.emlmrEnable, newEnable);
            pMld->bStaMldCfg.emlmrEnable = newEnable;
        } else if(swl_str_matches(pname, "EMLSREnabled")) {
            newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
            SAH_TRACEZ_INFO(ME, "%d: EMLSREnable oldValue:%d newValue:%d", pMld->unit, pMld->bStaMldCfg.emlsrEnable, newEnable);
            pMld->bStaMldCfg.emlsrEnable = newEnable;
        } else if(swl_str_matches(pname, "STREnabled")) {
            newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
            SAH_TRACEZ_INFO(ME, "%d: STREnable oldValue:%d newValue:%d", pMld->unit, pMld->bStaMldCfg.strEnable, newEnable);
            pMld->bStaMldCfg.strEnable = newEnable;
        } else if(swl_str_matches(pname, "NSTREnabled")) {
            newEnable = swl_trl_fromInt(amxc_var_get_const_int8_t(newValue));
            SAH_TRACEZ_INFO(ME, "%d: NSTREnable oldValue:%d newValue:%d", pMld->unit, pMld->bStaMldCfg.nstrEnable, newEnable);
            pMld->bStaMldCfg.nstrEnable = newEnable;
        }
    }
    SAH_TRACEZ_OUT(ME);
}

SWLA_DM_HDLRS(sbSTAMLDCfgHdlrs, ARR(), .objChangedCb = s_setbSTAMLDConfig_ocf);

void _wld_bSTAMLD_setConf_ocf(const char* const sig_name,
                              const amxc_var_t* const data,
                              void* const priv) {
    swla_dm_procObjEvtOfLocalDm(&sbSTAMLDCfgHdlrs, sig_name, data, priv);
}
