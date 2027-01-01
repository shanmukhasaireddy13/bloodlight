// Windows owns clipboard history. Only read on picker open or explicit selection.
// Use the SDK's C projection so the release stays a single native Blood executable.
#include <roapi.h>
#include <windows.applicationmodel.datatransfer.h>

typedef __x_ABI_CWindows_CApplicationModel_CDataTransfer_CIClipboardStatics2 HistoryApi;
typedef __x_ABI_CWindows_CApplicationModel_CDataTransfer_CIClipboardHistoryItem HistoryItem;
typedef __x_ABI_CWindows_CApplicationModel_CDataTransfer_CIClipboardHistoryItemsResult HistoryResult;
typedef __x_ABI_CWindows_CApplicationModel_CDataTransfer_CIDataPackageView HistoryContent;
typedef __FIAsyncOperation_1_Windows__CApplicationModel__CDataTransfer__CClipboardHistoryItemsResult HistoryOp;
typedef __FIVectorView_1_Windows__CApplicationModel__CDataTransfer__CClipboardHistoryItem HistoryView;
typedef enum __x_ABI_CWindows_CApplicationModel_CDataTransfer_CClipboardHistoryItemsResultStatus HistoryStatus;
typedef enum __x_ABI_CWindows_CApplicationModel_CDataTransfer_CSetHistoryItemAsContentStatus RestoreStatus;

// IClipboardStatics2 and IAsyncInfo from the Windows SDK.
static const IID history_iid = {0xd2ac1b6a,0xd29f,0x554b,{0xb3,3,0xf0,0x45,0x23,0x45,0xfe,2}};
static const IID async_iid = {0x36,0,0,{0xc0,0,0,0,0,0,0,0x46}};
#define HIST_RELEASE(obj) do { if (obj) (obj)->lpVtbl->Release(obj); } while (0)
#define HISTORY_LIMIT 50u
#define PREVIEW_UNITS 160u

// No text, image data or COM objects survive in the native cache. Stable Windows
// IDs let a selection survive new entries appearing while the picker is open.
static struct { uint32_t token; HSTRING key; } history_keys[HISTORY_LIMIT];
static uint32_t history_token;

static void history_forget(void) {
    for (size_t i=0; i<HISTORY_LIMIT; ++i) WindowsDeleteString(history_keys[i].key);
    memset(history_keys,0,sizeof(history_keys));
}

static HRESULT history_wait(IUnknown *op, ULONGLONG deadline) {
    IAsyncInfo *info=NULL;
    HRESULT hr=op->lpVtbl->QueryInterface(op,&async_iid,(void **)&info);
    if (FAILED(hr)) return hr;
    AsyncStatus state=Started;
    while (SUCCEEDED(hr=info->lpVtbl->get_Status(info,&state)) && state==Started) {
        if (GetTickCount64()>=deadline) {
            info->lpVtbl->Cancel(info);
            hr=HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            break;
        }
        // The clipboard factory requires an STA. Pump its COM callbacks while awaiting WinRT.
        MsgWaitForMultipleObjectsEx(0,NULL,2,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        MSG msg;
        while (PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (SUCCEEDED(hr) && state!=Completed) {
        HRESULT error=E_FAIL;
        info->lpVtbl->get_ErrorCode(info,&error);
        hr=FAILED(error) ? error : E_FAIL;
    }
    HIST_RELEASE(info);
    return hr;
}

static int32_t history_fetch(HistoryApi *api, HistoryView **view, ULONGLONG deadline) {
    HistoryOp *op=NULL;
    HistoryResult *result=NULL;
    HistoryStatus status;
    boolean enabled=FALSE;
    HRESULT hr=api->lpVtbl->IsHistoryEnabled(api,&enabled);
    if (SUCCEEDED(hr) && !enabled) return WINUI_ERR_HISTORY_OFF;
    if (SUCCEEDED(hr)) hr=api->lpVtbl->GetHistoryItemsAsync(api,&op);
    if (SUCCEEDED(hr)) hr=history_wait((IUnknown *)op,deadline);
    if (SUCCEEDED(hr)) hr=op->lpVtbl->GetResults(op,&result);
    if (SUCCEEDED(hr)) hr=result->lpVtbl->get_Status(result,&status);
    int32_t rc=WINUI_ERR_FAILED;
    if (SUCCEEDED(hr)) {
        if (status==ClipboardHistoryItemsResultStatus_ClipboardHistoryDisabled) rc=WINUI_ERR_HISTORY_OFF;
        else if (status==ClipboardHistoryItemsResultStatus_AccessDenied) rc=WINUI_ERR_ACCESS;
        else if (status==ClipboardHistoryItemsResultStatus_Success) {
            hr=result->lpVtbl->get_Items(result,view);
            if (SUCCEEDED(hr)) rc=WINUI_OK;
        }
    }
    HIST_RELEASE(result);
    HIST_RELEASE(op);
    return hr==E_ACCESSDENIED ? WINUI_ERR_ACCESS : rc;
}

static bool history_contains(HistoryContent *content, const wchar_t *format) {
    boolean has=FALSE;
    HSTRING name=NULL;
    if (SUCCEEDED(WindowsCreateString(format,(UINT32)wcslen(format),&name))) {
        content->lpVtbl->Contains(content,name,&has);
        WindowsDeleteString(name);
    }
    return has!=FALSE;
}

// Build only a one-line preview. Restoring the original item preserves all its
// formats, newlines and content beyond the displayed prefix.
static uint32_t history_preview(HistoryItem *item, char *preview, int cap, ULONGLONG deadline) {
    HistoryContent *content=NULL;
    __FIAsyncOperation_1_HSTRING *op=NULL;
    HSTRING text=NULL;
    uint32_t chars=0;
    strcpy_s(preview,cap,"Clipboard item");
    if (FAILED(item->lpVtbl->get_Content(item,&content))) return 0;
    if (history_contains(content,L"Text") &&
        SUCCEEDED(content->lpVtbl->GetTextAsync(content,&op)) &&
        SUCCEEDED(history_wait((IUnknown *)op,deadline)) &&
        SUCCEEDED(op->lpVtbl->GetResults(op,&text))) {
        UINT32 n=0;
        const wchar_t *raw=WindowsGetStringRawBuffer(text,&n);
        wchar_t line[PREVIEW_UNITS];
        int used=0;
        for (UINT32 j=0; j<n; j++) {
            wchar_t c=raw[j];
            if (c<0xdc00 || c>0xdfff) ++chars;
            if (used>= (int)PREVIEW_UNITS) continue;
            if (c<=32 || c==0x2028 || c==0x2029) {
                if (!used || line[used-1]==L' ') continue;
                c=L' ';
            }
            line[used++]=c;
        }
        if (used && line[used-1]>=0xd800 && line[used-1]<=0xdbff) --used;
        int count=WideCharToMultiByte(CP_UTF8,0,line,used,preview,cap-1,NULL,NULL);
        if (count>0) preview[count]=0;
        else strcpy_s(preview,cap,"Blank text");
    } else if (history_contains(content,L"Bitmap")) strcpy_s(preview,cap,"Image");
    else if (history_contains(content,L"HTML Format")) strcpy_s(preview,cap,"HTML");
    else if (history_contains(content,L"Rich Text Format")) strcpy_s(preview,cap,"Rich text");
    WindowsDeleteString(text);
    HIST_RELEASE(op);
    HIST_RELEASE(content);
    return chars;
}

typedef struct {
    uint8_t *out;
    size_t cap, used;
    HSTRING restore;
    bool clear;
} HistoryRequest;

static int32_t history_items(HistoryApi *api, HistoryRequest *req) {
    if (req->clear) {
        boolean cleared=FALSE;
        return SUCCEEDED(api->lpVtbl->ClearHistory(api,&cleared)) && cleared ? WINUI_OK : WINUI_ERR_FAILED;
    }
    ULONGLONG deadline=GetTickCount64()+1500;
    HistoryView *view=NULL;
    int32_t rc=history_fetch(api,&view,deadline);
    if (rc!=WINUI_OK) return rc;
    UINT32 count=0, shown=0;
    if (FAILED(view->lpVtbl->get_Size(view,&count))) rc=WINUI_ERR_FAILED;
    else if (req->restore) rc=WINUI_ERR_NOT_FOUND;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t now=((uint64_t)ft.dwHighDateTime<<32)|ft.dwLowDateTime;
    for (UINT32 i=0; i<count && shown<HISTORY_LIMIT; ++i) {
        HistoryItem *item=NULL;
        if (FAILED(view->lpVtbl->GetAt(view,i,&item))) continue;
        HSTRING key=NULL;
        if (FAILED(item->lpVtbl->get_Id(item,&key)) || !key) { HIST_RELEASE(item); continue; }
        if (req->restore) {
            INT32 cmp=-1;
            WindowsCompareStringOrdinal(key,req->restore,&cmp);
            WindowsDeleteString(key);
            if (cmp!=0) { HIST_RELEASE(item); continue; }
            RestoreStatus status;
            HRESULT hr=api->lpVtbl->SetHistoryItemAsContent(api,item,&status);
            rc=FAILED(hr) ? WINUI_ERR_FAILED :
               status==SetHistoryItemAsContentStatus_Success ? WINUI_OK :
               status==SetHistoryItemAsContentStatus_ItemDeleted ? WINUI_ERR_NOT_FOUND : WINUI_ERR_ACCESS;
            HIST_RELEASE(item);
            break;
        }
        struct __x_ABI_CWindows_CFoundation_CDateTime when={0};
        item->lpVtbl->get_Timestamp(item,&when);
        uint64_t stamp=(uint64_t)when.UniversalTime;
        uint64_t age=stamp && now>stamp ? (now-stamp)/10000000u : 0;
        char preview[PREVIEW_UNITS*3+1];
        uint32_t chars=history_preview(item,preview,sizeof(preview),deadline);
        HIST_RELEASE(item);
        if (++history_token==0) ++history_token;
        int len=snprintf((char *)req->out+req->used,req->cap-req->used,"%u\t%u\t%llu\t%s\n",
                         history_token,chars,(unsigned long long)age,preview);
        if (len<0 || (size_t)len>=req->cap-req->used) {
            WindowsDeleteString(key);
            rc=WINUI_ERR_FAILED;
            break;
        }
        history_keys[shown].key=key;
        history_keys[shown++].token=history_token;
        req->used+=(size_t)len;
    }
    HIST_RELEASE(view);
    return rc;
}

// Keep WinRT work off the shell's STA. The caller owns the buffers and joins
// before returning to Blood. No idle thread, listener or persistent database.
static DWORD WINAPI history_worker(void *arg) {
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return (DWORD)WINUI_ERR_FAILED;
    HistoryApi *api=NULL;
    HSTRING name=NULL;
    const wchar_t *class_name=L"Windows.ApplicationModel.DataTransfer.Clipboard";
    HRESULT hr=WindowsCreateString(class_name,(UINT32)wcslen(class_name),&name);
    if (SUCCEEDED(hr)) hr=RoGetActivationFactory(name,&history_iid,(void **)&api);
    int32_t rc=SUCCEEDED(hr) ? history_items(api,arg) :
               hr==E_ACCESSDENIED ? WINUI_ERR_ACCESS : WINUI_ERR_UNSUPPORTED;
    HIST_RELEASE(api);
    WindowsDeleteString(name);
    RoUninitialize();
    return (DWORD)rc;
}

static int32_t history_run(HistoryRequest *req) {
    HANDLE worker=CreateThread(NULL,0,history_worker,req,0,NULL);
    if (!worker) return WINUI_ERR_FAILED;
    WaitForSingleObject(worker,INFINITE);
    DWORD code=(DWORD)WINUI_ERR_FAILED;
    GetExitCodeThread(worker,&code);
    CloseHandle(worker);
    return (int32_t)code;
}

int32_t blood_winui_clipboard_history_list(uint8_t *out,size_t cap,uint64_t *len) {
    if (!out || !cap || !len) return WINUI_ERR_INVALID_ARG;
    *len=0;
    history_forget();
    HistoryRequest req={.out=out,.cap=cap};
    int32_t rc=history_run(&req);
    if (rc==WINUI_OK) *len=req.used;
    else history_forget();
    return rc;
}

int32_t blood_winui_clipboard_history_clear(void) {
    g_suppress_deactivate=true;
    int answer=MessageBoxW(g_cursor_hwnd,L"Clear Windows clipboard history for all apps?\nPinned items will remain.",
                           L"BloodLight",MB_YESNO|MB_DEFBUTTON2|MB_ICONWARNING);
    g_suppress_deactivate=false;
    if (answer!=IDYES) return WINUI_OK;
    HistoryRequest req={.clear=true};
    return history_run(&req);
}
