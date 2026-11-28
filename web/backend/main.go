package main

import (
	"context"
	"fmt"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"adam-backend/internal/api"
	"adam-backend/internal/config"
	"adam-backend/internal/db"
	"adam-backend/internal/graph"
	"adam-backend/internal/mqtt"
	"adam-backend/internal/queue"
	"adam-backend/internal/sse"
)

func main() {
	log.Println("Memulai Project ADAM - gateway")

	// 1. Memuat konfigurasi.
	cfg, err := config.LoadConfig()
	if err != nil {
		log.Fatalf("[FATAL] Konfigurasi tidak valid: %v", err)
	}
	log.Printf("[Config] Port: %d | Host: %s | DB: %s", cfg.Port, cfg.Host, cfg.DatabasePath)

	// 2. Menginisialisasi SQLite.
	database, err := db.Open(cfg.DatabasePath)
	if err != nil {
		log.Fatalf("[FATAL] Gagal inisialisasi SQLite: %v", err)
	}
	defer database.Close()
	log.Println("[Database] SQLite berhasil dimuat dalam mode WAL.")

	// Membersihkan request yang tertinggal dari proses sebelumnya saat startup.
	_, _ = database.Conn().Exec("DELETE FROM requests WHERE status IN ('queued', 'dispatched', 'serving')")

	// 3. Memastikan akun admin tersedia.
	if err := database.SeedAdmin(cfg.AdminEmail, cfg.AdminPassword); err != nil {
		log.Printf("[WARN] Gagal seed admin: %v", err)
	} else {
		log.Printf("[Auth] Akun admin terdaftar: %s", cfg.AdminEmail)
	}

	// 4. Menginisialisasi graph jika belum ada atau masih menggunakan versi lama.
	activeG, _, err := database.GetActiveGraph()
	if err != nil || activeG == nil || len(activeG.Nodes) < 5 {
		log.Println("[graph] Menginisialisasi graph standar Project ADAM (19 node A s.d. S)...")
		dummyGraph := &graph.GraphData{
			Nodes: []string{
				"A", "B", "C", "D",
				"E", "F", "G", "H",
				"I", "J", "K", "L",
				"M", "N", "O", "P", "Q", "R", "S",
			},
			Edges: []graph.Edge{
				// Baris 0
				{From: "A", To: "B", Weight: 3, Direction: "E"},
				{From: "B", To: "C", Weight: 30, Direction: "E"},
				{From: "C", To: "D", Weight: 6, Direction: "E"},
				// Vertikal dari baris 0 ke baris 1
				{From: "A", To: "E", Weight: 9, Direction: "S"},
				{From: "B", To: "F", Weight: 1, Direction: "S"},
				{From: "D", To: "H", Weight: 2, Direction: "S"},
				// Baris 1
				{From: "E", To: "F", Weight: 26, Direction: "E"},
				{From: "F", To: "G", Weight: 47, Direction: "E"},
				{From: "G", To: "H", Weight: 15, Direction: "E"},
				// Vertikal dari baris 1 ke baris 2
				{From: "E", To: "I", Weight: 5, Direction: "S"},
				{From: "G", To: "K", Weight: 14, Direction: "S"},
				{From: "H", To: "L", Weight: 19, Direction: "S"},
				// Baris 2
				{From: "I", To: "J", Weight: 2, Direction: "E"},
				{From: "J", To: "K", Weight: 8, Direction: "E"},
				{From: "K", To: "L", Weight: 4, Direction: "E"},
				// Vertikal dari baris 2 ke baris 3
				{From: "I", To: "M", Weight: 21, Direction: "S"},
				{From: "J", To: "N", Weight: 33, Direction: "S"},
				{From: "L", To: "P", Weight: 12, Direction: "S"},
				// Baris 3
				{From: "M", To: "N", Weight: 7, Direction: "E"},
				{From: "N", To: "O", Weight: 40, Direction: "E"},
				{From: "O", To: "P", Weight: 6, Direction: "E"},
				{From: "P", To: "Q", Weight: 10, Direction: "E"},
				{From: "Q", To: "R", Weight: 2, Direction: "E"},
				// Dari baris 3 menuju node S
				{From: "R", To: "S", Weight: 13, Direction: "N"},
			},
			Positions: map[string]graph.Position{
				"A": {X: 120, Y: 120},
				"B": {X: 280, Y: 120},
				"C": {X: 440, Y: 120},
				"D": {X: 600, Y: 120},

				"E": {X: 120, Y: 260},
				"F": {X: 280, Y: 260},
				"G": {X: 440, Y: 260},
				"H": {X: 600, Y: 260},

				"I": {X: 120, Y: 400},
				"J": {X: 280, Y: 400},
				"K": {X: 440, Y: 400},
				"L": {X: 600, Y: 400},

				"M": {X: 120, Y: 540},
				"N": {X: 280, Y: 540},
				"O": {X: 440, Y: 540},
				"P": {X: 600, Y: 540},
				"Q": {X: 740, Y: 540},
				"R": {X: 880, Y: 540},
				"S": {X: 880, Y: 400},
			},
		}
		if matrix, err := graph.BuildMatrix(dummyGraph); err == nil {
			ver, _ := database.SaveNewGraph(dummyGraph, matrix)
			log.Printf("[graph] Graf standar ADAM terinisialisasi (versi: %d, 19 node)", ver)
		} else {
			log.Printf("[graph] Error inisialisasi graf: %v", err)
		}
	} else {
		log.Printf("[graph] Graf aktif ditemukan: versi %d (%d node, %d edge)", activeG.Version, len(activeG.Nodes), len(activeG.Edges))
	}

	// 5. Broker MQTT tertanam (opsional sebagai cadangan).
	var embeddedBroker *mqtt.EmbeddedBroker
	if cfg.EmbeddedMQTT {
		embeddedBroker, _ = mqtt.StartEmbeddedBroker()
		if embeddedBroker != nil {
			defer embeddedBroker.Close()
		}
	}

	// 6. Hub SSE.
	sseHub := sse.NewHub()
	log.Println("[SSE Hub] Server-Sent Events hub aktif.")

	// 7. Klien gateway MQTT.
	mqttClient := mqtt.NewGatewayClient(cfg.MQTTBroker, cfg.MQTTUsername, cfg.MQTTPassword, sseHub)
	if err := mqttClient.Connect(); err != nil {
		log.Printf("[WARN] MQTT connect warning: %v", err)
	}
	defer mqttClient.Close()

	// 8. Engine queue dan dispatcher.
	queueEngine := queue.NewQueueEngine(database, mqttClient, sseHub)
	queueEngine.Start()
	defer queueEngine.Stop()
	log.Println("[queue Engine] Dispatcher queue aktif.")

	// 9. Router dan server API.
	server := api.NewServer(cfg, database, mqttClient, queueEngine, sseHub)
	handler := server.SetupRoutes()

	addr := fmt.Sprintf("%s:%d", cfg.Host, cfg.Port)
	httpServer := &http.Server{
		Addr:         addr,
		Handler:      handler,
		ReadTimeout:  15 * time.Second,
		WriteTimeout: 60 * time.Second, // Batas waktu tulis diperpanjang untuk SSE.
		IdleTimeout:  120 * time.Second,
	}

	go func() {
		log.Printf("HTTP API gateway mendengarkan di http://localhost:%d", cfg.Port)
		if err := httpServer.ListenAndServe(); err != nil && err != http.ErrServerClosed {
			log.Fatalf("[FATAL] HTTP server error: %v", err)
		}
	}()

	// Penghentian layanan secara bertahap.
	quit := make(chan os.Signal, 1)
	signal.Notify(quit, syscall.SIGINT, syscall.SIGTERM)
	<-quit

	log.Println("\n[Shutdown] Menutup layanan Project ADAM...")
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()

	if err := httpServer.Shutdown(ctx); err != nil {
		log.Printf("[Shutdown] error saat shutdown HTTP server: %v", err)
	}

	log.Println("[Shutdown] Server selesai dinonaktifkan.")
}

