package mqtt

import (
	"log"
	"net"

	mqttserver "github.com/mochi-mqtt/server/v2"
	"github.com/mochi-mqtt/server/v2/hooks/auth"
	"github.com/mochi-mqtt/server/v2/listeners"
)

type EmbeddedBroker struct {
	server *mqttserver.Server
}

func StartEmbeddedBroker() (*EmbeddedBroker, error) {
	// Memeriksa apakah port 1883 sudah digunakan.
	ln, err := net.Listen("tcp", "127.0.0.1:1883")
	if err != nil {
		log.Printf("[MQTT Broker] Port 1883 sudah digunakan oleh broker eksternal. Melewati embedded broker.")
		return nil, nil
	}
	ln.Close()

	server := mqttserver.New(nil)

	// Mengizinkan semua koneksi pada broker tertanam.
	_ = server.AddHook(new(auth.AllowHook), nil)

	// Pendengar TCP untuk MQTT.
	tcp := listeners.NewTCP(listeners.Config{
		ID:      "tcp-1883",
		Address: "0.0.0.0:1883",
	})
	if err := server.AddListener(tcp); err != nil {
		log.Printf("[MQTT Broker] Gagal menambahkan TCP listener: %v", err)
		return nil, err
	}

	// Pendengar WebSocket pada port 8083 untuk koneksi browser.
	wsLn, err := net.Listen("tcp", "0.0.0.0:8083")
	if err == nil {
		wsLn.Close()
		ws := listeners.NewWebsocket(listeners.Config{
			ID:      "ws-8083",
			Address: "0.0.0.0:8083",
		})
		_ = server.AddListener(ws)
	}

	go func() {
		log.Println("[MQTT Broker] Memulai Embedded MQTT Broker pada 0.0.0.0:1883 & ws 0.0.0.0:8083...")
		if err := server.Serve(); err != nil {
			log.Printf("[MQTT Broker] Server dihentikan: %v", err)
		}
	}()

	return &EmbeddedBroker{server: server}, nil
}

func (b *EmbeddedBroker) Close() error {
	if b != nil && b.server != nil {
		return b.server.Close()
	}
	return nil
}

