// TimeoutTimer.cpp / DeliveryTimer.cpp of the original daemon, reconstructed in one translation
// unit.  Both original source names and line numbers are kept explicitly in the log records.
#include "DealerState.h"
#include "../BloodLib/Daemon.h"
#include "../BloodLib/Timer.h"
#include "../BloodLib/Network.h"

#include <time.h>
#include <vector>

namespace market {

// Implemented locally in DealerState.cpp (the shared headers are not modified).
int DealerConfigInt(const wchar_t* name, int defaultValue);

namespace {

const wchar_t* const kTimeoutTag = L"timeout timer";
const wchar_t* const kDeliveryTag = L"delivery timer";
const wchar_t* const kTimeoutFunc = L"TimeoutTimer::HandleEvent";
const wchar_t* const kDeliveryFunc = L"DeliveryTimer::HandleEvent";

class TimeoutTimerObject : public blood::Timer {
public:
    void HandleEvent() override {
        // Protect the object while it is executing (StopDealerTimers may run on another thread).
        AddRef();
        TimeoutTimerHandleEvent();
        Release();
    }
};

class DeliveryTimerObject : public blood::Timer {
public:
    void HandleEvent() override {
        AddRef();
        DeliveryTimerHandleEvent();
        Release();
    }
};

TimeoutTimerObject* g_timeoutTimer = NULL;
DeliveryTimerObject* g_deliveryTimer = NULL;
bool g_stoppingTimers = false;

// The original read AgentChannelManager+0x28 (the single authenticated agent channel).  The
// reconstructed ChannelManager does not expose its session list, so the connection state is
// published locally by DealerSetAgentConnected(); the default is the original's "no agent" path.
bool g_agentConnected = false;

int TimeoutIntervalSeconds() { return DealerConfigInt(L"timeout-check-interval", 20); }
int DeliveryIntervalSeconds() { return DealerConfigInt(L"delivery-check-interval", 60); }
int RuleResetHour() { return DealerConfigInt(L"rule-reset-time", 6); }

blood::TimerQueue* Queue() {
    blood::Daemon* daemon = blood::Daemon::Instance();
    return daemon ? daemon->Timers() : blood::DaemonTimers();
}

// Original states 1, 2, 7 and 8 suppress the timer entirely.
bool Runnable() {
    blood::Daemon* daemon = blood::Daemon::Instance();
    if (!daemon) return true; // direct unit-test calls have no daemon instance
    if (daemon->IsTerminated()) return false;
    int state = daemon->State();
    return !(state == 1 || state == 2 || state == 7 || state == 8);
}

void Reschedule(blood::Timer* timer, int seconds, const wchar_t* file, int line,
                const wchar_t* message, const wchar_t* tag, const wchar_t* func) {
    if (!timer || g_stoppingTimers || !Runnable()) return;
    blood::TimerQueue* queue = Queue();
    u32 delay = seconds > 0 ? (u32)seconds * 1000u : 1000u;
    if (!queue || !queue->Add(delay, timer)) {
        // TimerQueue::Add() AddRefs only on success; the current (fired) reference is still
        // released by the queue, so no reference is leaked on failure.
        blood::LogWrite(0, file, line, L"[%s], %s; %s", tag, func, message);
    }
}

void CheckSaleExpiration() {
    DealerState* state = DealerState::Instance();
    time_t now = time(NULL);
    int ruleReset = RuleResetHour();

    for (size_t i = 0; i < state->sales.size(); ++i) {
        const MarketDB::SaleRow& sale = state->sales[i];
        if (sale.saleStatus != 2 || sale.saleExpirationTime <= 0) continue;
        if (sale.saleExpirationTime > now) continue;

        std::vector<SqlValue> params;
        std::vector<SqlValue> outputs;
        std::vector<SqlRow> rows;
        int ret = 0;
        bool ok = false;
        if (sale.saleType == 1) { // auction: usp_ExpireAuction(SaleID, RuleResetTime, DeliveryCount OUTPUT)
            params.push_back(SqlValue::Big(sale.saleId));
            params.push_back(SqlValue::Int(ruleReset));
            outputs.push_back(SqlValue::Int(0));
            ok = MarketDB::Call(L"usp_ExpireAuction", params, &outputs, &rows, &ret);
        } else { // instant sale: usp_ExpireSale(SaleID, DeliveryID OUTPUT, Title, Body)
            params.push_back(SqlValue::Big(sale.saleId));
            outputs.push_back(SqlValue::Big(0));
            outputs.push_back(SqlValue::Text(L"", 64));
            outputs.push_back(SqlValue::Text(L"", 512));
            ok = MarketDB::Call(L"usp_ExpireSale", params, &outputs, &rows, &ret);
        }
        if (!ok) {
            blood::LogWrite(0, L"TimeoutEvent.cpp", 75,
                L"[%s], %s; failed to expire sale, dbRetValue:%d, saleId:0x%I64X",
                L"timeout event", L"TimeoutEvent::processTimeout", ret ? ret : 1, sale.saleId);
        } else {
            blood::LogWrite(1, L"TimeoutEvent.cpp", 109,
                L"[%s], %s; succeeded to expire sale, saleId:0x%I64X",
                L"timeout event", L"TimeoutEvent::processTimeout", sale.saleId);
        }
    }
}

void CheckDelivery() {
    if (!g_agentConnected) {
        blood::LogWrite(1, L"DeliveryTimer.cpp", 48,
            L"[%s], %s; market agent is not connecting; cannot send packet; timer will try to send at next time again",
            kDeliveryTag, L"DeliveryTimer::checkDelivery");
        return;
    }

    DealerState* state = DealerState::Instance();
    for (size_t i = 0; i < state->deliveries.size(); ++i) {
        MarketDB::DeliveryRow& delivery = state->deliveries[i];
        // 1 = waiting, 2 = failure waiting for retry: both are eligible to be reported.
        if (delivery.status != 1 && delivery.status != 2) continue;
        std::vector<SqlValue> params;
        params.push_back(SqlValue::Big(delivery.deliveryId));
        int ret = 0;
        if (MarketDB::Call(L"usp_UpdateStatusToReporting", params, NULL, NULL, &ret)) {
            delivery.status = 3;
            blood::LogWrite(1, L"Postman.cpp", 77,
                L"[%s], %s; succeeded to update job status [reporting status], deliveryId:0x%I64X",
                L"postman", L"Postman::DeliverPost", delivery.deliveryId);
        } else {
            blood::LogWrite(0, L"Postman.cpp", 74,
                L"[%s], %s; failed to update job status [reporting status], dbRetValue:%d, deliveryId:0x%I64X",
                L"postman", L"Postman::DeliverPost", ret ? ret : 1, delivery.deliveryId);
        }
    }
}

} // namespace

// Lets the channel code publish the authenticated-agent state without changing shared headers.
void DealerSetAgentConnected(bool connected) { g_agentConnected = connected; }

void TimeoutTimerHandleEvent() {
    if (!Runnable()) return;
    blood::LogWrite(1, L"TimeoutTimer.cpp", 27,
        L"[%s], %s; <BEGIN TIMER HANDLER>", kTimeoutTag, kTimeoutFunc);
    CheckSaleExpiration();
    blood::LogWrite(1, L"TimeoutTimer.cpp", 31,
        L"[%s], %s; <END TIMER HANDLER>", kTimeoutTag, kTimeoutFunc);
    Reschedule(g_timeoutTimer, TimeoutIntervalSeconds(), L"TimeoutTimer.cpp", 36,
        L"failed to add timeout timer", kTimeoutTag, kTimeoutFunc);
}

void DeliveryTimerHandleEvent() {
    if (!Runnable()) return;
    blood::LogWrite(1, L"DeliveryTimer.cpp", 25,
        L"[%s], %s; <BEGIN TIMER HANDLER>", kDeliveryTag, kDeliveryFunc);
    CheckDelivery();
    blood::LogWrite(1, L"DeliveryTimer.cpp", 29,
        L"[%s], %s; <END TIMER HANDLER>", kDeliveryTag, kDeliveryFunc);
    Reschedule(g_deliveryTimer, DeliveryIntervalSeconds(), L"DeliveryTimer.cpp", 34,
        L"failed to add delivery timer", kDeliveryTag, kDeliveryFunc);
}

bool StartDealerTimers() {
    blood::TimerQueue* queue = Queue();
    if (!queue) {
        blood::LogWrite(0, L"MarketDealerDaemon.cpp", 445,
            L"[%s], %s; failed to add timeout timer", L"market dealerd",
            L"MarketDealerDaemon::startTimer");
        blood::LogWrite(0, L"MarketDealerDaemon.cpp", 453,
            L"[%s], %s; failed to add delivery timer", L"market dealerd",
            L"MarketDealerDaemon::startTimer");
        return false;
    }

    // The original queues the first event after one second, then uses the configured intervals.
    if (!g_timeoutTimer) {
        g_timeoutTimer = new TimeoutTimerObject();
        if (!queue->Add(1000, g_timeoutTimer)) {
            blood::LogWrite(0, L"MarketDealerDaemon.cpp", 445,
                L"[%s], %s; failed to add timeout timer", L"market dealerd",
                L"MarketDealerDaemon::startTimer");
            g_timeoutTimer->Release();
            g_timeoutTimer = NULL;
        }
    }

    if (!g_deliveryTimer) {
        g_deliveryTimer = new DeliveryTimerObject();
        if (!queue->Add(1000, g_deliveryTimer)) {
            blood::LogWrite(0, L"MarketDealerDaemon.cpp", 453,
                L"[%s], %s; failed to add delivery timer", L"market dealerd",
                L"MarketDealerDaemon::startTimer");
            g_deliveryTimer->Release();
            g_deliveryTimer = NULL;
        }
    }
    return g_timeoutTimer != NULL && g_deliveryTimer != NULL;
}

void StopDealerTimers() {
    g_stoppingTimers = true;
    blood::TimerQueue* queue = Queue();

    if (g_timeoutTimer) {
        if (queue) queue->Remove(g_timeoutTimer);
        g_timeoutTimer->Release(); // drop the creator's reference (the queue's is gone)
        g_timeoutTimer = NULL;
    }
    if (g_deliveryTimer) {
        if (queue) queue->Remove(g_deliveryTimer);
        g_deliveryTimer->Release();
        g_deliveryTimer = NULL;
    }
    g_stoppingTimers = false;
}

} // namespace market
