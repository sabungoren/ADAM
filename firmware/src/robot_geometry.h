#ifndef SRC_ROBOT_GEOMETRY_H
#define SRC_ROBOT_GEOMETRY_H

// Dimensi fisik robot ADAM dan geometri marker node.
// Semua jarak dalam mm, diukur dari tepi depan body, arah maju = +x.
// Poros putar = pusat body, karena roda dipasang simetris di 4 pojok.

// --- Body & sensor ---------------------------------------------------------
#define ROBOT_BODY_LEN_MM 250.0f    // body tanpa TCS & BFD
#define ROBOT_TCS_MODULE_MM 25.0f   // modul TCS, mepet tepi body
#define ROBOT_TCS_SPOT_MM 12.5f     // spot = tengah modul
#define ROBOT_BFD_EDGE_MM 45.0f     // sensor BFD kiri/kanan dari tepi body
#define ROBOT_BFD_CENTER_MM 60.0f   // sensor BFD tengah dari tepi body
#define ROBOT_LATERAL_SPAN_MM 60.0f // jarak sensor kiri ke kanan
// Koreksi terukur jarak TCS -> poros terhadap nilai geometri nominal. Negatif =
// jarak nyata lebih pendek (approach ikut memendek). Untuk tuning cepat tanpa
// reflash pakai 'cal adist'; nilai ini hanya default saat boot/reset.
#define ROBOT_D_TCS_OFFSET_MM (-12.0f)

// --- Geometri turunan ------------------------------------------------------
#define ROBOT_PIVOT_MM (ROBOT_BODY_LEN_MM / 2.0f)                                   // 125.0
#define ROBOT_D_TCS_MM (ROBOT_PIVOT_MM + ROBOT_TCS_SPOT_MM + ROBOT_D_TCS_OFFSET_MM) // 125.5
#define ROBOT_D_BFD_CENTER_MM (ROBOT_PIVOT_MM + ROBOT_BFD_CENTER_MM)                // 185.0
#define ROBOT_DELTA_TCS_BFD_MM (ROBOT_BFD_CENTER_MM - ROBOT_TCS_SPOT_MM)            // 47.5

// --- Marker node -----------------------------------------------------------
#define MARKER_GREEN_SIZE_MM 70.0f                   // hijau persegi
#define MARKER_FRAME_MM 15.0f                        // frame hitam
#define MARKER_HALF_MM (MARKER_GREEN_SIZE_MM / 2.0f) // 35.0
// L_eff = panjang hijau yang benar-benar memicu TCS, bukan 70 mm kertas.
// TCS membaca titik: deteksi mulai saat tepi depan spot menyentuh hijau dan
// berakhir saat tepi belakangnya lepas, sehingga L_eff ~= hijau + diameter spot.
// Terukur: transit 148 ms pada 560 mm/s -> 82,9 mm (70 + ~13 mm spot).
#define MARKER_L_EFF_MM 82.9f

// --- Approach --------------------------------------------------------------
// Jarak poros ke node saat TCS berada di green-enter.
#define APPROACH_FROM_ENTER_MM (ROBOT_D_TCS_MM + MARKER_HALF_MM) // 160.5

#endif
