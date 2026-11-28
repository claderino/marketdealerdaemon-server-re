// BloodLib - base of all log media (original: source\LogMedia.cpp).
#include "BloodLib.h"

SOURCE_FILE("LogMedia.cpp");

namespace blood {

LogMedia::LogMedia() : queueHead_(NULL), queueTail_(NULL) {
    InitializeCriticalSectionAndSpinCount(&queueLock_, 4000);
}

bool LogMedia::WriteRecord(LogBuffer* record) {
    if (!record) return true;
    wchar_t timestamp[64];
    swprintf_s(timestamp, 64, L"%04d/%02d/%02d-%02d:%02d:%02d.%03d%s%s",
               record->stamp.wYear, record->stamp.wMonth, record->stamp.wDay,
               record->stamp.wHour, record->stamp.wMinute, record->stamp.wSecond,
               record->stamp.wMilliseconds, L",", L"");
    const wchar_t* base = record->file;
    for (const wchar_t* p = record->file; p && *p; ++p) {
        if (*p == L'\\' || *p == L'/') base = p + 1;
    }
    return WriteLog(record->level, timestamp, base, record->line, record->text);
}

bool LogMedia::AddRecord(LogBuffer* record) {
    if (!record) return true;
    QueueNode* node = new QueueNode;
    node->record = record;
    node->next = NULL;
    record->AddRef();
    EnterCriticalSection(&queueLock_);
    if (queueTail_) queueTail_->next = node; else queueHead_ = node;
    queueTail_ = node;
    LeaveCriticalSection(&queueLock_);
    return true;
}

void LogMedia::FlushQueue() {
    EnterCriticalSection(&queueLock_);
    QueueNode* head = queueHead_;
    queueHead_ = queueTail_ = NULL;
    LeaveCriticalSection(&queueLock_);
    while (head) {
        QueueNode* next = head->next;
        WriteRecord(head->record);
        head->record->Release();
        delete head;
        head = next;
    }
}

} // namespace blood
