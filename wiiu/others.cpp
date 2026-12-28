// The console's other libraries: who the user is, the network (there's none), the home menu's part in a program's life.
#include "cafe.h"

// What the user's console would say, by its settings' names
u32 g_language = 1;  // 0 Japanese, English, French, German, Italian, Spanish, Chinese, Korean, Dutch, Portuguese, Russian, Chinese (traditional)
u32 g_region = 4;    // 1 Japan, 2 America, 4 Europe
u32 user_setting(const std::string &name, u32 otherwise) {
    if (name == "cafe.language") return g_language;
    if (name == "cafe.cntry_reg") return g_region == 1 ? 1 : g_region == 2 ? 49 : 110;
    if (name == "cafe.initial_launch") return 2;
    if (name == "cafe.eula_agree" || name == "cafe.version") return 1;
    if (name == "p_acct1.permit_network_communication") return 0;
    return otherwise;
}
void player_mii(u8 *to);  // wiiu/mii.cpp
u32 shared_font(u32, u32 &size) { return size = 0, 0; }

namespace {
u32 zero() { return 0; }
u32 one() { return 1; }
u32 no_network() { return 0xA0B3D200; }   // (a result below 0: it can't)
u32 GetSlotNo() { return 1; }
u32 GetPrincipalId() { return 0x80000001; }
u32 GetPersistentId() { return 0x80000001; }
u32 GetParental(u8 *to, u32) { if (to) *to = 1; return 0; }  // (the account whose limits count: the first, with none)
u32 made(u32 self) { if (!self) self = heap_alloc(0x100, 8); return self ? self : system_alloc(0x100, 8); }  // (a constructor's: where it is)
void last_error(b32 *to) { if (to) *to = 0; }
s32 none() { return -1; }
u32 GetMii(u8 *to) { if (to) player_mii(to); return 0; }
u32 same(u32 v) { return v; }
u32 nothing_in(b32 *to) { if (to) *to = 0; return 0; }
u32 GetTransferableId(b64 *to) { if (to) *to = 0x100000001ull; return 0; }
u32 GetUuid(u8 *to) { if (to) for (u32 k = 0; k < 16; k++) to[k] = k + 1; return 0; }
u32 GetAccountId(char *to) { if (to) *to = 0; return 0; }
u32 GetMiiName(b16 *to) { const char *s = "Cachalote"; if (to) for (u32 k = 0; k < 10; k++) to[k] = (u8)s[k]; return 0; }
u32 GetCountry(char *to) { if (to) memcpy(to, g_region == 1 ? "JP" : g_region == 2 ? "US" : "ES", 3); return 0; }
u64 no_title() { return 0; }
s32 MICInit(u32, u32, u32, b32 *error) { if (error) *error = (u32)-1; return -1; }  // (there's no microphone)

const Export k_act[] = {
    NAMED("Initialize__Q2_2nn3actFv", zero), NAMED("Finalize__Q2_2nn3actFv", zero), NAMED("GetSlotNo__Q2_2nn3actFv", GetSlotNo), NAMED("GetPrincipalId__Q2_2nn3actFv", GetPrincipalId),
    NAMED("GetPersistentId__Q2_2nn3actFv", GetPersistentId), NAMED("GetParentalControlSlotNoEx__Q2_2nn3actFPUcUc", GetParental), NAMED("IsNetworkAccount__Q2_2nn3actFv", zero),
    NAMED("GetNumOfAccounts__Q2_2nn3actFv", one), NAMED("IsSlotOccupied__Q2_2nn3actFUc", one),
    NAMED("GetMii__Q2_2nn3actFP12FFLStoreData", GetMii), NAMED("GetMiiEx__Q2_2nn3actFP12FFLStoreDataUc", GetMii), NAMED("GetMiiName__Q2_2nn3actFPw", GetMiiName),
    NAMED("GetTransferableIdEx__Q2_2nn3actFPULUiUc", GetTransferableId), NAMED("GetSimpleAddressId__Q2_2nn3actFv", one), NAMED("GetUuid__Q2_2nn3actFP7ACTUuid", GetUuid),
    NAMED("GetAccountId__Q2_2nn3actFPc", GetAccountId), NAMED("GetCountry__Q2_2nn3actFPc", GetCountry), NAMED("GetUtcOffset__Q2_2nn3actFv", no_title), NAMED("HasNfsAccount__Q2_2nn3actFv", zero),
    NAMED("GetErrorCode__Q2_2nn3actFRCQ2_2nn6Result", zero), NAMED("AcquireNexServiceToken__Q2_2nn3actFP26ACTNexAuthenticationResultUi", no_network),
};
const Export k_ac[] = {
    NAMED("Initialize__Q2_2nn2acFv", zero), NAMED("Finalize__Q2_2nn2acFv", zero), NAMED("Connect__Q2_2nn2acFv", no_network), NAMED("Close__Q2_2nn2acFv", zero),
    NAMED("GetLastErrorCode__Q2_2nn2acFPUi", last_error),
    NAMED("IsApplicationConnected__Q2_2nn2acFPb", GetAccountId), NAMED("GetAssignedAddress__Q2_2nn2acFPUl", no_network), NAMED("GetAssignedSubnet__Q2_2nn2acFPUl", no_network),
};
const Export k_boss[] = {
    NAMED("Initialize__Q2_2nn4bossFv", zero), NAMED("Finalize__Q2_2nn4bossFv", zero), NAMED("IsInitialized__Q2_2nn4bossFv", one), NAMED("__ct__Q3_2nn4boss17PlayReportSettingFv", made),
    NAMED("__ct__Q3_2nn4boss4TaskFv", made), NAMED("Register__Q3_2nn4boss4TaskFRQ3_2nn4boss11TaskSetting", no_network), NAMED("StartScheduling__Q3_2nn4boss4TaskFb", no_network),
    NAMED("Initialize__Q3_2nn4boss17PlayReportSettingFPvUi", zero), NAMED("Initialize__Q3_2nn4boss4TaskFPCcUi", zero), NAMED("IsRegistered__Q3_2nn4boss4TaskCFv", zero),
    NAMED("Set__Q3_2nn4boss17PlayReportSettingFUiT1", zero), NAMED("Unregister__Q3_2nn4boss4TaskFv", zero), NAMED("__dt__Q3_2nn4boss17PlayReportSettingFv", zero),
    NAMED("__dt__Q3_2nn4boss4TaskFv", zero),
    NAMED("__ct__Q3_2nn4boss5TitleFUiQ3_2nn4boss7TitleID", made), NAMED("__ct__Q3_2nn4boss7TitleIDFUL", made), NAMED("__ct__Q3_2nn4boss15NbdlTaskSettingFv", made),
    NAMED("__ct__Q3_2nn4boss10TaskResultFQ2_2nn6Result", made), NAMED("__dt__Q3_2nn4boss5TitleFv", zero), NAMED("__dt__Q3_2nn4boss15NbdlTaskSettingFv", zero),
    NAMED("Initialize__Q3_2nn4boss15NbdlTaskSettingFPCcLT1", zero), NAMED("Initialize__Q3_2nn4boss4TaskFPCc", zero), NAMED("Run__Q3_2nn4boss4TaskFb", no_network),
    NAMED("Wait__Q3_2nn4boss4TaskFUiQ3_2nn4boss13TaskWaitState", zero), NAMED("GetOptoutFlag__Q3_2nn4boss5TitleCFv", zero), NAMED("SetOptoutFlag__Q3_2nn4boss5TitleFb", zero),
    NAMED("UpdateLifeTimeSec__Q3_2nn4boss4TaskFL", zero), NAMED("ErrorCode__Q3_2nn4boss10TaskResultCFv", zero),
};
const Export k_olv[] = {
    NAMED("Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam", no_network), NAMED("Finalize__Q2_2nn3olvFv", zero), NAMED("IsInitialized__Q2_2nn3olvFv", zero),
    NAMED("__ct__Q3_2nn3olv15InitializeParamFv", made), NAMED("__ct__Q3_2nn3olv18DownloadedPostDataFv", made), NAMED("__ct__Q3_2nn3olv19DownloadedTopicDataFv", made),
    NAMED("__ct__Q3_2nn3olv19StartPortalAppParamFv", made), NAMED("__ct__Q3_2nn3olv25DownloadPostDataListParamFv", made),
    NAMED("__ct__Q3_2nn3olv28UploadEmpathyToPostDataParamFv", made), NAMED("__ct__Q3_2nn3olv28UploadPostDataByPostAppParamFv", made),
    NAMED("DownloadPostDataList__Q2_2nn3olvFPQ3_2nn3olv19DownloadedTopicDataPQ3_2nn3olv18DownloadedPostDataPUiUiPCQ3_2nn3olv25DownloadPostDataListParam", no_network),
};
const Export k_sockets[] = {
    NAMED("socket_lib_init", zero), NAMED("socket_lib_finish", zero), NAMED("NSSLInit", zero), NAMED("NSSLFinish", zero), NAMED("htonl", same), NAMED("htons", same), NAMED("ntohl", same),
    NAMED("ntohs", same), NAMED("socket", none), NAMED("mw_socket", none), NAMED("bind", none), NAMED("send", none), NAMED("sendto", none), NAMED("recv", none), NAMED("recvfrom", none),
    NAMED("select", none), NAMED("setsockopt", none), NAMED("getsockname", none), NAMED("shutdown", none), NAMED("socketclose", zero), NAMED("socketlasterr", zero), NAMED("gethostbyname", zero),
    NAMED("set_resolver_allocator", zero), NAMED("NSSLCreateContext", none), NAMED("NSSLDestroyContext", zero), NAMED("NSSLAddServerPKIGroups", none),
};
const Export k_curl[] = {NAMED("curl_global_init_mem", zero), NAMED("curl_global_cleanup", zero), NAMED("mw_curl_easy_init", zero), NAMED("curl_easy_cleanup", zero)};
const Export k_sysapp[] = {
    NAMED("SYSLaunchAccount", zero), NAMED("SYSLaunchSettings", zero), NAMED("_SYSGetSystemApplicationTitleId", no_title), NAMED("SYSSwitchToSyncControllerOnHBM", zero),
    NAMED("SYSSwitchToBrowserForViewer", zero), NAMED("SYSRelaunchTitle", zero),
};
// The players' own network, as another library has it: there isn't any
const Export k_olv2[] = {
    NAMED("Initialize__Q2_2nn3olvFPCQ3_2nn3olv15InitializeParam", no_network), NAMED("Finalize__Q2_2nn3olvFv", zero), NAMED("IsInitialized__Q2_2nn3olvFv", zero), NAMED("Cancel__Q2_2nn3olvFv", zero),
    NAMED("GetErrorCode__Q2_2nn3olvFRCQ2_2nn6Result", zero), NAMED("__ct__Q3_2nn3olv15InitializeParamFv", made), NAMED("SetReportTypes__Q3_2nn3olv15InitializeParamFUi", zero),
    NAMED("SetWork__Q3_2nn3olv15InitializeParamFPUcUi", zero), NAMED("__ct__Q3_2nn3olv16UploadedPostDataFv", made), NAMED("__ct__Q3_2nn3olv18DownloadedPostDataFv", made),
    NAMED("__ct__Q3_2nn3olv19StartPortalAppParamFv", made), NAMED("__ct__Q3_2nn3olv19UploadPostDataParamFv", made), NAMED("__ct__Q3_2nn3olv19UploadedCommentDataFv", made),
    NAMED("__ct__Q3_2nn3olv21DownloadedCommentDataFv", made), NAMED("__ct__Q3_2nn3olv28DownloadCommentDataListParamFv", made), NAMED("__ct__Q3_2nn3olv28UploadPostDataByPostAppParamFv", made),
    NAMED("__ct__Q3_2nn3olv31UploadCommentDataByPostAppParamFv", made), NAMED("__ct__Q4_2nn3olv6hidden24UploadViolationDataParamFv", made),
    NAMED("__ct__Q4_2nn3olv6hidden25UploadSystemPostDataParamFv", made), NAMED("__dt__Q3_2nn3olv15UploadParamBaseFv", zero), NAMED("__dt__Q3_2nn3olv16UploadedDataBaseFv", zero),
    NAMED("__dt__Q3_2nn3olv28UploadPostDataByPostAppParamFv", zero),
};
// Who's a friend, what's done while nobody looks, and the microphone
const Export k_fp[] = {
    NAMED("Initialize__Q2_2nn2fpFv", zero), NAMED("IsInitialized__Q2_2nn2fpFv", one), NAMED("LoginAsync__Q2_2nn2fpFPFQ2_2nn6ResultPv_vPv", no_network), NAMED("Logout__Q2_2nn2fpFv", zero),
    NAMED("RegisterAccountAsync__Q2_2nn2fpFPFQ2_2nn6ResultPv_vPv", no_network), NAMED("ResultToErrorCode__Q2_2nn2fpFQ2_2nn6Result", zero),
};
const Export k_ndm[] = {
    NAMED("Initialize__Q2_2nn3ndmFv", zero), NAMED("Finalize__Q2_2nn3ndmFv", zero), NAMED("SuspendDaemons__Q2_2nn3ndmFUi", zero), NAMED("ResumeDaemons__Q2_2nn3ndmFUi", zero),
};
const Export k_mic[] = {
    OURS(MICInit), NAMED("MICUninit", zero), NAMED("MICOpen", none), NAMED("MICClose", none), NAMED("MICGetStatus", none), NAMED("MICGetState", none), NAMED("MICSetState", none),
    NAMED("MICSetDataConsumed", none),
};
const Export k_procui[] = {  // (always in front: 0)
    NAMED("ProcUIInit", zero), NAMED("ProcUIInitEx", zero), NAMED("ProcUIShutdown", zero), NAMED("ProcUIProcessMessages", zero), NAMED("ProcUIInForeground", one), NAMED("ProcUIIsRunning", one),
    NAMED("ProcUIInShutdown", zero), NAMED("ProcUIDrawDoneRelease", zero), NAMED("ProcUIRegisterCallback", zero), NAMED("ProcUIRegisterCallbackCore", zero), NAMED("ProcUISetMEM1Storage", zero), NAMED("ProcUISetBucketStorage", zero),
};
const Joins a("nn_act", k_act), b("nn_ac", k_ac), c("nn_boss", k_boss), d("nn_olv", k_olv), e("nsysnet", k_sockets), f("nlibcurl", k_curl), g("sysapp", k_sysapp), h("proc_ui", k_procui),
    i("nn_olv2", k_olv2), j("nn_fp", k_fp), k("nn_ndm", k_ndm), l("mic", k_mic);
}  // namespace
