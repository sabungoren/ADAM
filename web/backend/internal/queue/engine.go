package queue

import (
	"fmt"
	"log"
	"sync"
	"time"

	"adam-backend/internal/db"
	"adam-backend/internal/mqtt"
	"adam-backend/internal/sse"
)

type QueueEngine struct {
	sync.Mutex
	database       *db.DB
	mqttClient     *mqtt.GatewayClient
	hub            *sse.Hub
	stopChan       chan struct{}
	activeReqID    uint16
	activeID       int64
	dispatchedTime time.Time
	ackReceived    bool
	autoSimulate   bool // Mengaktifkan simulasi otomatis saat robot offline.
}

func NewQueueEngine(database *db.DB, mqttClient *mqtt.GatewayClient, hub *sse.Hub) *QueueEngine {
	qe := &QueueEngine{
		database:     database,
		mqttClient:   mqttClient,
		hub:          hub,
		stopChan:     make(chan struct{}),
		autoSimulate: false, // Nonaktif secara default; gateway hanya memproses queue saat robot online.
	}

	// Menghubungkan callback MQTT ke engine.
	mqttClient.SetCallbacks(qe.HandleAck, qe.HandleError)

	return qe
}

func (qe *QueueEngine) SetAutoSimulate(enabled bool) {
	qe.Lock()
	qe.autoSimulate = enabled
	qe.Unlock()
}

func (qe *QueueEngine) IsAutoSimulate() bool {
	qe.Lock()
	defer qe.Unlock()
	return qe.autoSimulate
}

func (qe *QueueEngine) Start() {
	go qe.loop()
}

func (qe *QueueEngine) Stop() {
	close(qe.stopChan)
}

func (qe *QueueEngine) loop() {
	ticker := time.NewTicker(1 * time.Second)
	defer ticker.Stop()

	for {
		select {
		case <-qe.stopChan:
			return
		case <-ticker.C:
			if qe.IsAutoSimulate() {
				qe.mqttClient.KeepSimulatedAlive()
			}
			qe.evaluateQueue()
			qe.evaluateInFlight()
		}
	}
}

func (qe *QueueEngine) evaluateQueue() {
	qe.Lock()
	defer qe.Unlock()

	// 1. Memeriksa apakah sudah ada request in-flight aktif.
	inFlight, err := qe.database.GetActiveInFlightRequest()
	if err != nil {
		log.Printf("[queue Engine] error cek in-flight: %v", err)
		return
	}
	if inFlight != nil {
		// request lain masih diproses.
		return
	}

	// 2. Memeriksa keberadaan request dalam queue.
	oldest, err := qe.database.GetOldestQueuedRequest()
	if err != nil || oldest == nil {
		return
	}

	// 3. Memeriksa prasyarat pengiriman.
	// Mode pemeliharaan harus nonaktif.
	if qe.database.GetMaintenance() {
		return
	}

	// versi graf aktif harus tersedia.
	activeGraph, _, err := qe.database.GetActiveGraph()
	if err != nil || activeGraph == nil {
		return
	}

	state := qe.mqttClient.State()
	state.RLock()
	online := state.Online
	lastHeartbeat := state.LastHeartbeat
	status := state.Status
	trash := state.Trash
	botGraphVer := state.GraphVersion
	state.RUnlock()

	// Saat simulasi otomatis aktif dan robot offline, gunakan keadaan robot yang siap melayani.
	if !online && qe.autoSimulate {
		qe.mqttClient.UpdateSimulatedTelemetry("IDLE", "A", "", 100, 10, uint32(activeGraph.Version))
		online = true
		lastHeartbeat = time.Now()
		status = "IDLE"
		trash = 10
		botGraphVer = uint32(activeGraph.Version)
	}

	// Memeriksa status online dan heartbeat (maksimal 30 detik).
	if !online || time.Since(lastHeartbeat) > 30*time.Second {
		return
	}

	// Memeriksa status IDLE.
	if status != "IDLE" {
		return
	}

	// Memeriksa kapasitas sampah di bawah 95%.
	if trash >= 95 {
		log.Printf("[queue Engine] tempat sampah penuh (%d%%). Menolak dispatch.", trash)
		return
	}

	// Memeriksa kesesuaian versi graph.
	if botGraphVer != uint32(activeGraph.Version) || botGraphVer == 0 {
		log.Printf("[queue] versi graph robot (%d) tidak cocok dengan gateway (%d)", botGraphVer, activeGraph.Version)
		return
	}

	// 4. Mengirim job ke robot.
	wireReqID := uint16(oldest.RequestID & 0xFFFF)
	if wireReqID == 0 {
		wireReqID = 1
	}

	if err := qe.database.MarkDispatched(oldest.RequestID, int(wireReqID)); err != nil {
		log.Printf("[queue Engine] Gagal tandai dispatched: %v", err)
		return
	}

	qe.activeReqID = wireReqID
	qe.activeID = oldest.RequestID
	qe.dispatchedTime = time.Now()
	qe.ackReceived = false

	log.Printf("[queue Engine] Dispatch request_id=%d (req_id=0x%04X) ke node %s", oldest.RequestID, wireReqID, oldest.Node)
	_ = qe.database.AddLog("info", "request.dispatched", &oldest.RequestID, func(i int) *int { return &i }(int(wireReqID)), "", fmt.Sprintf("moveto terkirim ke robot (target node %s)", oldest.Node))

	// Mengirim perintah melalui MQTT.
	sendErr := qe.mqttClient.PublishMoveTo(wireReqID, oldest.Node)
	if sendErr != nil {
		log.Printf("[queue Engine] Info MQTT publish: %v", sendErr)
	}

	// Simulasi pergerakan hanya berjalan saat mode auto-simulate aktif.
	// Saat nonaktif, gateway hanya mengirim perintah ke armada fisik.
	if qe.autoSimulate {
		qe.mqttClient.SimulateRobotFlow(wireReqID, oldest.Node, activeGraph)
	}

	qe.BroadcastQueueUpdate()
}

func (qe *QueueEngine) evaluateInFlight() {
	qe.Lock()
	defer qe.Unlock()

	inFlight, err := qe.database.GetActiveInFlightRequest()
	if err != nil || inFlight == nil {
		return
	}

	now := time.Now()
	state := qe.mqttClient.State()
	state.RLock()
	status := state.Status
	cur := state.CurrentNode
	next := state.NextNode
	state.RUnlock()

	// 1. Memeriksa penyelesaian: robot berstatus IDLE di node target.
	if inFlight.Status == "serving" && status == "IDLE" && cur == inFlight.Node && next == "" {
		qe.completeRequest(inFlight.RequestID, inFlight.Node, "done", fmt.Sprintf("robot selesai di node %s.", inFlight.Node))
		return
	}

	// 2. Batas waktu ACK (10 detik).
	if inFlight.Status == "dispatched" && !qe.ackReceived && inFlight.DispatchedAt != nil {
		if now.Sub(*inFlight.DispatchedAt) > 10*time.Second {
			log.Printf("[queue Engine] ACK timeout untuk request_id=%d. Melakukan rekonsiliasi...", inFlight.RequestID)
			// Rekonsiliasi status berdasarkan posisi robot: MOVING, DWELL, atau IDLE di node target.
			if status == "MOVING" && next == inFlight.Node {
				_ = qe.database.UpdateRequestStatus(inFlight.RequestID, "serving", "", "")
				qe.ackReceived = true
			} else if status == "DWELL" && cur == inFlight.Node {
				_ = qe.database.UpdateRequestStatus(inFlight.RequestID, "serving", "", "")
				qe.ackReceived = true
			} else if status == "IDLE" && cur == inFlight.Node {
				qe.completeRequest(inFlight.RequestID, inFlight.Node, "done", fmt.Sprintf("robot selesai di node %s.", inFlight.Node))
				return
			} else if status == "ERROR" {
				qe.completeRequest(inFlight.RequestID, inFlight.Node, "failed", "robot dalam status ERROR")
				return
			}
		}
	}

	// 3. Batas waktu job (3 menit).
	if inFlight.DispatchedAt != nil && now.Sub(*inFlight.DispatchedAt) > 3*time.Minute {
		log.Printf("[queue Engine] job deadline (3m) terlampaui untuk request_id=%d", inFlight.RequestID)
		qe.completeRequest(inFlight.RequestID, inFlight.Node, "failed", "robot tidak menyelesaikan panggilan dalam batas waktu 3 menit.")
		return
	}
}

func (qe *QueueEngine) completeRequest(requestID int64, node, status, message string) {
	_ = qe.database.UpdateRequestStatus(requestID, status, "", message)
	_ = qe.database.AddLog("info", "request."+status, &requestID, nil, "", message)

	qe.activeID = 0
	qe.activeReqID = 0

	// Menyiarkan hasil panggilan.
	qe.hub.Broadcast("call_result", map[string]interface{}{
		"request_id": requestID,
		"node":       node,
		"status":     status,
		"message":    message,
	})

	qe.BroadcastQueueUpdate()
}

func (qe *QueueEngine) HandleAck(reqID uint16, result byte) {
	qe.Lock()
	defer qe.Unlock()

	inFlight, err := qe.database.GetActiveInFlightRequest()
	if err != nil || inFlight == nil {
		return
	}

	if uint16(inFlight.ReqID) != reqID {
		return
	}

	qe.ackReceived = true

	switch result {
	case mqtt.AckAccepted:
		_ = qe.database.UpdateRequestStatus(inFlight.RequestID, "serving", "", "")
		_ = qe.database.AddLog("info", "robot.ack", &inFlight.RequestID, func(i int) *int { return &i }(int(reqID)), "ACCEPTED", "job diterima ke mailbox robot")
		qe.BroadcastQueueUpdate()

	case mqtt.AckBusy:
		// Mengembalikan request ke queue.
		_ = qe.database.UpdateRequestStatus(inFlight.RequestID, "queued", "", "")
		qe.BroadcastQueueUpdate()

	case mqtt.AckDuplicate:
		_ = qe.database.UpdateRequestStatus(inFlight.RequestID, "serving", "", "")
		qe.BroadcastQueueUpdate()

	case mqtt.AckQueueFull, mqtt.AckInvalidTarget, mqtt.AckTrashFull:
		msg := fmt.Sprintf("Panggilan ditolak robot: %s", mqtt.AckToString(result))
		qe.completeRequest(inFlight.RequestID, inFlight.Node, "failed", msg)
	}
}

func (qe *QueueEngine) HandleError(reqID uint16, code byte) {
	qe.Lock()
	defer qe.Unlock()

	codeStr := mqtt.ErrorToString(code)
	log.Printf("[queue Engine] robot melaporkan error: %s (req_id=0x%04X)", codeStr, reqID)

	inFlight, _ := qe.database.GetActiveInFlightRequest()
	if inFlight != nil {
		msg := fmt.Sprintf("robot error %s: panggilan dibatalkan.", codeStr)
		qe.completeRequest(inFlight.RequestID, inFlight.Node, "failed", msg)
	}

	// Kebijakan pembatalan:
	// Membatalkan seluruh request dalam queue saat robot melaporkan error.
	cancelled, err := qe.database.ClearAllQueuedRequests()
	if err == nil && cancelled > 0 {
		log.Printf("[queue Engine] Membatalkan %d request queue karena robot ERROR", cancelled)
	}

	qe.BroadcastQueueUpdate()
}

func (qe *QueueEngine) BroadcastQueueUpdate() {
	queueList, err := qe.database.GetAllActiveQueue()
	if err == nil {
		qe.hub.Broadcast("queue_update", queueList)
	}
}

