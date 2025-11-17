/****************************************************************************
**
** SPDX-License-Identifier: BSD-2-Clause-Patent
**
** SPDX-FileCopyrightText: Copyright (c) 2023 SoftAtHome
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

#include <stdarg.h>    // needed for cmocka
#include <sys/types.h> // needed for cmocka
#include <setjmp.h>    // needed for cmocka
#include <cmocka.h>
#include "wld.h"
#include "wld_radio.h"
#include "wld_accesspoint.h"
#include "wld_apMld.h"
#include "wld_mld.h"
#include "wld_util.h"
#include "test-toolbox/ttb_mockTimer.h"
#include "../testHelper/wld_th_mockVendor.h"
#include "../testHelper/wld_th_radio.h"
#include "../testHelper/wld_th_dm.h"
#include "swl/ttb/swl_ttb.h"
#include "swl/swl_common.h"

#define ME "testTIDLinkMap"

static wld_th_dm_t dm;
static wld_mld_t* g_pMld = NULL;

const char* getLinkName(wld_mldLink_t* pLink) {
    const char* name = "unknown";
    ASSERTS_NOT_NULL(pLink, name, ME, "NULL");
    ASSERTS_NOT_NULL(pLink->pSSID, name, ME, "NULL");
    return pLink->pSSID->Name;
}

static swl_rc_ne s_autoAssignLinkIds(wld_mldLink_t* pLink) {
    ASSERTS_NOT_NULL(pLink, SWL_RC_INVALID_PARAM, ME, "Invalid link");
    ASSERTS_NOT_NULL(pLink->pMld, SWL_RC_INVALID_PARAM, ME, "Link has no MLD");

    int linkCount = 0;
    wld_mld_t* pMld = pLink->pMld;

    const swl_freqBand_e bandOrder[] = {SWL_FREQ_BAND_2_4GHZ, SWL_FREQ_BAND_5GHZ, SWL_FREQ_BAND_6GHZ};

    for(size_t i = 0; i < SWL_ARRAY_SIZE(bandOrder); i++) {
        amxc_llist_for_each(it, &pMld->links) {
            wld_mldLink_t* pLink = amxc_container_of(it, wld_mldLink_t, it);
            ASSERTS_NOT_NULL(pLink, SWL_RC_INVALID_PARAM, ME, "NULL link in MLD list");
            ASSERTS_NOT_NULL(pLink->pSSID, SWL_RC_INVALID_PARAM, ME, "NULL pSSID in MLD link");
            ASSERTS_NOT_NULL(pLink->pSSID->RADIO_PARENT, SWL_RC_INVALID_PARAM, ME, "NULL RADIO_PARENT in MLD link");

            swl_freqBand_e band = wld_rad_getFreqBand(pLink->pSSID->RADIO_PARENT);
            if(band == bandOrder[i]) {
                wld_mld_setLinkId(pLink, linkCount);
                linkCount++;
            }
        }
    }
    return SWL_RC_OK;
}

static void s_setRadioCapability1(T_Radio* pRad) {
    assert_non_null(pRad);
    snprintf(pRad->cap.tidLinkMapCapability, sizeof(pRad->cap.tidLinkMapCapability), "TTLM: All-to-Same Link");
}

static wld_mld_t* s_setupAPMLD(uint32_t mldUnit) {
    T_SSID* pSSID0 = dm.bandList[SWL_FREQ_BAND_2_4GHZ].vapPrivSSID;
    T_SSID* pSSID1 = dm.bandList[SWL_FREQ_BAND_5GHZ].vapPrivSSID;
    T_SSID* pSSID2 = dm.bandList[SWL_FREQ_BAND_6GHZ].vapPrivSSID;

    assert_non_null(pSSID0);
    assert_non_null(pSSID1);
    assert_non_null(pSSID2);

    T_Radio* pRad0 = pSSID0->RADIO_PARENT;
    T_Radio* pRad1 = pSSID1->RADIO_PARENT;
    T_Radio* pRad2 = pSSID2->RADIO_PARENT;

    pRad0->supportedStandards |= M_SWL_RADSTD_BE;
    pRad1->supportedStandards |= M_SWL_RADSTD_BE;
    pRad2->supportedStandards |= M_SWL_RADSTD_BE;

    s_setRadioCapability1(pRad0);

    memcpy(pSSID0->BSSID, pSSID0->MACAddress, sizeof(pSSID0->MACAddress));
    memcpy(pSSID1->BSSID, pSSID1->MACAddress, sizeof(pSSID1->MACAddress));
    memcpy(pSSID2->BSSID, pSSID2->MACAddress, sizeof(pSSID2->MACAddress));

    pSSID0->mldUnit = mldUnit;
    pSSID1->mldUnit = mldUnit;
    pSSID2->mldUnit = mldUnit;

    wld_mldLink_t* pLink0 = wld_mld_registerLink(pSSID0, pSSID0->mldUnit);
    assert_non_null(pLink0);
    s_autoAssignLinkIds(pLink0);

    wld_mldLink_t* pLink1 = wld_mld_registerLink(pSSID1, pSSID1->mldUnit);
    assert_non_null(pLink1);
    s_autoAssignLinkIds(pLink1);

    wld_mldLink_t* pLink2 = wld_mld_registerLink(pSSID2, pSSID2->mldUnit);
    assert_non_null(pLink2);
    s_autoAssignLinkIds(pLink2);

    wld_mld_setPrimaryLink(pLink0);

    wld_mld_t* pMld = pLink0->pMld;
    assert_non_null(pMld);
    assert_ptr_equal(pLink1->pMld, pMld);
    assert_ptr_equal(pLink2->pMld, pMld);
    assert_int_equal(amxc_llist_size(&pMld->links), 3);

    return pMld;
}

static int s_setupSuite(void** state _UNUSED) {
    assert_true(wld_th_dm_init(&dm));
    g_pMld = s_setupAPMLD(0);
    assert_non_null(g_pMld);
    return 0;
}

static int s_teardownSuite(void** state _UNUSED) {
    wld_th_dm_destroy(&dm);
    return 0;
}

static void test_createFirstEntry(void** state _UNUSED) {
    assert_non_null(g_pMld);
    assert_non_null(g_pMld->object);

    assert_int_equal(amxc_llist_size(&g_pMld->tidLinkMapList), 0);

    ttb_var_t* args = ttb_object_createArgs();
    assert_non_null(args);
    amxc_var_set_type(args, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(uint32_t, args, "tid", 0);
    amxc_var_add_key(cstring_t, args, "direction", "Uplink");
    amxc_var_add_key(cstring_t, args, "linkId", "0,1,2");
    amxc_var_add_key(bool, args, "enable", true);

    ttb_var_t* replyVar = NULL;
    ttb_reply_t* reply = ttb_object_callFun(dm.ttbBus, g_pMld->object, "addTIDLinkMap", &args, &replyVar);
    assert_true(ttb_object_replySuccess(reply));
    ttb_object_cleanReply(&reply, &replyVar);

    ttb_mockTimer_goToFutureMs(100);

    assert_int_equal(amxc_llist_size(&g_pMld->tidLinkMapList), 1);

    wld_tidLinkMap_t* entry = amxc_llist_it_get_data(amxc_llist_get_first(&g_pMld->tidLinkMapList), wld_tidLinkMap_t, it);
    assert_non_null(entry);
    assert_int_equal(entry->tid, 0);
    assert_string_equal(entry->direction, "Uplink");
    assert_int_equal(entry->linkIDCount, 3);
    assert_true(entry->enable);
}

static void test_rejectSecondEntry(void** state _UNUSED) {
    assert_non_null(g_pMld);

    assert_int_equal(amxc_llist_size(&g_pMld->tidLinkMapList), 1);

    ttb_var_t* args = ttb_object_createArgs();
    amxc_var_set_type(args, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(uint32_t, args, "tid", 1);
    amxc_var_add_key(cstring_t, args, "direction", "Downlink");
    amxc_var_add_key(cstring_t, args, "linkId", "0");
    amxc_var_add_key(bool, args, "enable", true);

    ttb_var_t* replyVar = NULL;
    ttb_reply_t* reply = ttb_object_callFun(dm.ttbBus, g_pMld->object, "addTIDLinkMap", &args, &replyVar);

    assert_false(ttb_object_replySuccess(reply));
    ttb_object_cleanReply(&reply, &replyVar);

    assert_int_equal(amxc_llist_size(&g_pMld->tidLinkMapList), 1);
}

static void test_deleteEntry(void** state _UNUSED) {

    ttb_var_t* args = ttb_object_createArgs();
    assert_non_null(args);
    amxc_var_set_type(args, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(uint32_t, args, "tid", 0);
    amxc_var_add_key(cstring_t, args, "direction", "Uplink");

    ttb_var_t* replyVar = NULL;
    ttb_reply_t* reply = ttb_object_callFun(dm.ttbBus, g_pMld->object, "delTIDLinkMap", &args, &replyVar);

    assert_true(ttb_object_replySuccess(reply));
    ttb_object_cleanReply(&reply, &replyVar);

    assert_int_equal(amxc_llist_size(&g_pMld->tidLinkMapList), 0);
}

static void test_modifyLinkID(void** state _UNUSED) {

    assert_non_null(g_pMld);

    ttb_var_t* args1 = ttb_object_createArgs();
    assert_non_null(args1);
    amxc_var_set_type(args1, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(uint32_t, args1, "tid", 0);
    amxc_var_add_key(cstring_t, args1, "direction", "Uplink");
    amxc_var_add_key(cstring_t, args1, "linkId", "0,1");
    amxc_var_add_key(bool, args1, "enable", true);

    ttb_var_t* replyVar1 = NULL;
    ttb_reply_t* reply1 = ttb_object_callFun(dm.ttbBus, g_pMld->object, "addTIDLinkMap", &args1, &replyVar1);
    assert_true(ttb_object_replySuccess(reply1));
    ttb_object_cleanReply(&reply1, &replyVar1);

    ttb_mockTimer_goToFutureMs(100);

    wld_tidLinkMap_t* entry = amxc_llist_it_get_data(amxc_llist_get_first(&g_pMld->tidLinkMapList), wld_tidLinkMap_t, it);
    assert_non_null(entry);
    assert_int_equal(entry->linkIDCount, 2);

    amxd_object_t* tidLinkMapTemplate = amxd_object_findf(g_pMld->object, "TIDLinkMap");
    assert_non_null(tidLinkMapTemplate);

    amxd_object_t* tidLinkMapInst = NULL;
    amxd_object_for_each(instance, it, tidLinkMapTemplate) {
        tidLinkMapInst = amxc_container_of(it, amxd_object_t, it);
        break;
    }
    assert_non_null(tidLinkMapInst);

    assert_true(swl_typeCharPtr_commitObjectParam(tidLinkMapInst, "LinkID", "0,1,2"));
    ttb_mockTimer_goToFutureMs(100);

    wld_tidLinkMap_t* pEntry = amxc_llist_it_get_data(amxc_llist_get_first(&g_pMld->tidLinkMapList), wld_tidLinkMap_t, it);
    assert_non_null(pEntry);
    assert_int_equal(pEntry->linkIDCount, 3);
    assert_int_equal(pEntry->linkIDs[0], 0);
    assert_int_equal(pEntry->linkIDs[1], 1);
    assert_int_equal(pEntry->linkIDs[2], 2);

    ttb_var_t* args2 = ttb_object_createArgs();
    assert_non_null(args2);
    amxc_var_set_type(args2, AMXC_VAR_ID_HTABLE);
    amxc_var_add_key(uint32_t, args2, "tid", 0);
    amxc_var_add_key(cstring_t, args2, "direction", "Uplink");

    ttb_var_t* replyVar2 = NULL;
    ttb_reply_t* reply2 = ttb_object_callFun(dm.ttbBus, g_pMld->object, "delTIDLinkMap", &args2, &replyVar2);

    assert_true(ttb_object_replySuccess(reply2));
    ttb_object_cleanReply(&reply2, &replyVar2);
}

int main(int argc _UNUSED, char* argv[] _UNUSED) {
    sahTraceSetLevel(TRACE_LEVEL_INFO);
    sahTraceAddZone(500, "apTtlm");

    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_createFirstEntry),
        cmocka_unit_test(test_rejectSecondEntry),
        cmocka_unit_test(test_deleteEntry),
        cmocka_unit_test(test_modifyLinkID),
    };

    int rc = cmocka_run_group_tests(tests, s_setupSuite, s_teardownSuite);
    sahTraceClose();
    return rc;
}
