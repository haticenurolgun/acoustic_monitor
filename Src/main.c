/**
 ******************************************************************************
 * @file           : main.c
 * @brief          : STM32 Bare-Metal Akustik Monitör
 *                  ADC okuması, Timer tabanlı gecikmesiz kontrol
 *                   ve Event (Olay) State Machine yapısı.
 ******************************************************************************
 */

#include <stdint.h>
#include <stdio.h>


// 1. DONANIM BASE ADRESLERİ

#define RCC_BASE    0x40023800 // Reset and Clock Control (RCC) base adresi
#define GPIOA_BASE  0x40020000 // GPIO Port A base adresi
#define USART2_BASE 0x40004400 // USART2 base adresi
#define ADC1_BASE   0x40012000 // ADC1 base adresi
#define TIM2_BASE   0x40000000 // TIM2 base adresi


// 2. REGISTER POINTER'LARI

// RCC (Saat Hattı) Register'ları
uint32_t *RCC_AHB1ENR = (uint32_t *)(RCC_BASE + 0x30); // AHB1 peripheral clock enable
uint32_t *RCC_APB1ENR = (uint32_t *)(RCC_BASE + 0x40); // APB1 peripheral clock enable
uint32_t *RCC_APB2ENR = (uint32_t *)(RCC_BASE + 0x44); // APB2 peripheral clock enable

// GPIOA Register'ları
uint32_t *GPIOA_MODER = (uint32_t *)(GPIOA_BASE + 0x00); // Port mod konfigürasyonu
uint32_t *GPIOA_ODR   = (uint32_t *)(GPIOA_BASE + 0x14); // Port çıkış veri register'ı
uint32_t *GPIOA_AFRL  = (uint32_t *)(GPIOA_BASE + 0x20); // Alternatif fonksiyon (Düşük pinler)

// USART2 Register'ları
uint32_t *USART2_SR  = (uint32_t *)(USART2_BASE + 0x00); // Durum (Status) register'ı
uint32_t *USART2_DR  = (uint32_t *)(USART2_BASE + 0x04); // Veri (Data) register'ı
uint32_t *USART2_BRR = (uint32_t *)(USART2_BASE + 0x08); // Baudrate konfigürasyonu
uint32_t *USART2_CR1 = (uint32_t *)(USART2_BASE + 0x0C); // Kontrol register 1

// ADC1 Register'ları
uint32_t *ADC1_SR    = (uint32_t *)(ADC1_BASE + 0x00); // Durum register'ı
uint32_t *ADC1_CR2   = (uint32_t *)(ADC1_BASE + 0x08); // Kontrol register 2
uint32_t *ADC1_SMPR2 = (uint32_t *)(ADC1_BASE + 0x10); // Örnekleme süresi (Kanal 0-9)
uint32_t *ADC1_SQR3  = (uint32_t *)(ADC1_BASE + 0x34); // Dönüşüm sıra konfigürasyonu
uint32_t *ADC1_DR    = (uint32_t *)(ADC1_BASE + 0x4C); // Dönüşüm sonucu veri register'ı

// TIM2 Register'ları
uint32_t *TIM2_CR1 = (uint32_t *)(TIM2_BASE + 0x00); // Kontrol register 1
uint32_t *TIM2_EGR = (uint32_t *)(TIM2_BASE + 0x14); // Event generation register
uint32_t *TIM2_CNT = (uint32_t *)(TIM2_BASE + 0x24); // Sayaç değer register'ı
uint32_t *TIM2_PSC = (uint32_t *)(TIM2_BASE + 0x28); // Prescaler (Ön bölücü)
uint32_t *TIM2_ARR = (uint32_t *)(TIM2_BASE + 0x2C); // Auto-reload register'ı


// 3. YARDIMCI FONKSİYONLAR


void EkranaHarfYaz(char harf) {
    // TXE (Transmit Data Register Empty) bayrağı 1 olana kadar bekle
    while (!(*USART2_SR & (1 << 7)));
    *USART2_DR = harf; // Veriyi DR register'ına yaz
}

void EkranaYaziYaz(char *yazi) {
    // Null-terminator görene kadar karakterleri sırayla gönder
    while (*yazi) {
        EkranaHarfYaz(*yazi);
        yazi++;
    }
}

uint16_t SensorOku(uint8_t kanal) {
    *ADC1_SQR3 = kanal;     // İlk dönüşüm sırasına (SQ1) ilgili kanalı yaz
    *ADC1_CR2 |= (1 << 30); // SWSTART: Yazılımsal olarak ADC dönüşümünü başlat

    // EOC  1 olana kadar bekle(dönüşüm bitene kadar bekle)
    while(!(*ADC1_SR & (1 << 1)));

    return (uint16_t)*ADC1_DR; // 12-bit ADC sonucunu döndür
}

uint16_t SesSiddetiOku(uint8_t kanal) {
    uint16_t min_val = 4095; // 12-bit max değer
    uint16_t max_val = 0;    // Min değer

    uint32_t baslangic = *TIM2_CNT; // başlangıç zamanını kaydet

    // 10 ms'lik zaman penceresi boyunca sinyali tara
    while((*TIM2_CNT - baslangic) < 10) {
        uint16_t okunan = SensorOku(kanal);

        // Peak tespiti
        if(okunan > max_val) { max_val = okunan; }

        // min değer tespiti
        if(okunan < min_val) { min_val = okunan; }
    }

    // Peak-to-Peak genliği döndür
    return (max_val - min_val);
}

void KronometreKur(void) {
    *RCC_APB1ENR |= (1 << 0); // TIM2 peripheral clock aktif et
    *TIM2_PSC = 16000 - 1;    // 16MHz clock hızını 1kHz'e (1ms periyot) düşür
    *TIM2_ARR = 0xFFFFFFFF;   // Sayaç limitini maksimum değere ayarla
    *TIM2_EGR |= (1 << 0);    // Update Generation (UG) ile prescaler değerini yükle
    *TIM2_CR1 |= (1 << 0);    // CEN (Counter Enable) bitini 1 yap, sayacı başlat
}


// 4. MAIN FONKSİYONU

int main(void) {

    KronometreKur(); // 1ms çözünürlüklü donanım sayacını başlat

    // Clock Configuration
    *RCC_AHB1ENR |= (1 << 0);   // Enable GPIOA clock
    *RCC_APB1ENR |= (1 << 17);  // Enable USART2 clock
    *RCC_APB2ENR |= (1 << 8);   // Enable ADC1 clock

    // GPIO Configuration
    // PA5 -> Output mode
    *GPIOA_MODER &= ~(3 << 10); // Clear PA5 mode bits
    *GPIOA_MODER |=  (1 << 10); // Set PA5 as output

    // PA2 -> USART2 TX alternate function
    *GPIOA_MODER &= ~(3 << 4);  // Clear PA2 mode bits
    *GPIOA_MODER |=  (2 << 4);  // Set alternate function mode
    *GPIOA_AFRL &= ~(0xF << 8); // Clear AFRL bits for PA2
    *GPIOA_AFRL |=  (0x07 << 8);// Select AF7 (USART2)

    // PA0 and PA1 -> Analog input mode
    *GPIOA_MODER |= (3 << 0);   // Set PA0 as analog input (mic)
    *GPIOA_MODER |= (3 << 2);   // Set PA1 as analog input (pot)

    // USART2 Configuration
    *USART2_BRR = 139;          // Set baud rate to 115200
    *USART2_CR1 |= (1 << 3);    // Enable transmitter (TE)
    *USART2_CR1 |= (1 << 13);   // Enable USART module (UE)

    // ADC Configuration
    *ADC1_SQR3 = 0;             // Select ADC channel 0
    *ADC1_CR2 |= (1 << 0);      // Enable ADC converter

    // ADC Sample Time Configuration
    *ADC1_SMPR2 |= (7 << 0);    // Set long sample time for channel 0.
    *ADC1_SMPR2 |= (7 << 3);    // Set long sample time for channel 1

    // Başlangıç mesajı
    EkranaYaziYaz("System Ready. Event Mode Active.\r\n");

    // --- DEĞİŞKENLER (Event State Machine İçin) ---
    uint16_t ses_degeri = 0;
    uint16_t esik_degeri = 0

    char logMesaji[100]; // UART üzerinden gönderilecek string buffer

    uint8_t  is_event_active = 0;     // Olay durum bayrağı (0: Pasif, 1: Aktif)
    uint32_t event_start_time = 0;    // Olayın başladığı an (TIM2_CNT)
    uint16_t event_peak = 0;          // Olay süresince ölçülen max genlik
    uint32_t global_event_count = 0;  // Toplam yakalanan olay sayısı

    uint32_t last_bg_log = 0;         // Son arka plan (Background) log zamanı

    // --- ANA DÖNGÜ ---
    while(1) {

        // 1. PA1 üzerinden potansiyometre değerini oku ve 0-511 aralığına ölçekle
        esik_degeri = SensorOku(1) / 8;

        // 2. PA0 üzerinden peak-to-peak genliği oku (10ms blokajlı pencere)
        ses_degeri = SesSiddetiOku(0);

        // 3. EVENT (OLAY) KONTROL MANTIĞI
        if(ses_degeri > esik_degeri) {

            *GPIOA_ODR |= (1 << 5); // PA5 High (LED ON)

            // Olay esnasında zirve (Peak) değerini güncelle
            if(ses_degeri > event_peak) {
                event_peak = ses_degeri;
            }

            // Yeni bir olay başlıyorsa ilk atamaları yap
            if(is_event_active == 0) {
                is_event_active = 1;              // event aktifleştir
                event_start_time = *TIM2_CNT;     // Başlangıç zaman damgasını al
                global_event_count++;             // Olay sayacını artır
                event_peak = ses_degeri;          // Zirve başlangıç değeri
            }

        } else {

            // Eğer genlik eşiğin altına düştüyse ve olay hala aktif görünüyorsa: Olay bitti
            if(is_event_active == 1) {

                // Olay süresini hesapla
                uint32_t duration = *TIM2_CNT - event_start_time;

                // Olay özetini UART üzerinden formatlayıp gönderm
                sprintf(logMesaji, "EVENT #%lu | Peak: %u | Duration: %lu ms\r\n",
                        global_event_count, event_peak, duration);
                EkranaYaziYaz(logMesaji);

                is_event_active = 0;     // Olay flag Reset
                *GPIOA_ODR &= ~(1 << 5); // PA5 Low (LED OFF)
            }
        }

        // 4. PERIODIC BACKGROUND LOG (2000 ms = 2 Saniye)
        // İşlemci UART blokajına girmesin diye durum sadece seyrek aralıklarla yazdırılır
        if(*TIM2_CNT - last_bg_log >= 2000) {

            last_bg_log = *TIM2_CNT; // Log zamanını güncelle

            // Arka plan durum mesajı (İngilizce Format)
            sprintf(logMesaji, "[STATUS] Threshold: %u | Total Events: %lu\r\n",
                    esik_degeri, global_event_count);
            EkranaYaziYaz(logMesaji);

        }
    }
}
