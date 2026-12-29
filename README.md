<h1 align="center">SwitchDeck</h1>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="romfs/logo_dark.png">
    <img src="romfs/logo_light.png" width="250" height="250" alt="SwitchDeck logo">
  </picture>
</p>

<p align="center">
  <strong><b>(EN)</b> Turn your Nintendo Switch into a Stream Deck control panel.</strong><br><br>
  <strong><b>(TR)</b> Nintendo Switch’ini Stream Deck kontrol paneline dönüştür.</strong>
</p>

<p align="center">
  <a href="#en-setup-and-usage-guide"><img src="https://img.shields.io/badge/English-2563EB?style=for-the-badge" alt="English guide"></a>
  <a href="#tr-kurulum-ve-kullanim-rehberi"><img src="https://img.shields.io/badge/T%C3%BCrk%C3%A7e-E11D48?style=for-the-badge" alt="Türkçe rehber"></a>
  <a href="https://github.com/sertay1/switchdeck/releases"><img src="https://img.shields.io/badge/Releases-15803D?style=for-the-badge&logo=github&logoColor=white" alt="Releases"></a>
  <a href="https://hb-app.store/switch/SwitchDeck"><img src="https://img.shields.io/badge/HB%20App%20Store-0F766E?style=for-the-badge" alt="HB App Store"></a>
  <a href="#screenshots"><img src="https://img.shields.io/badge/Screenshots-6D28D9?style=for-the-badge" alt="Screenshots · Ekran görüntüleri"></a>
</p>

<p align="center">
  <img src="docs/images/switchdeck-setup.png" alt="Nintendo Switch OLED running SwitchDeck on a gaming desk" width="1000">
</p>

<a name="en-setup-and-usage-guide"></a>

## EN - What SwitchDeck does

Open your PC’s **Macro Deck 3** pages on the Switch. Run macros, change tracks, and adjust volume while you play or stream.

- **Macros and media** — Use buttons with the touchscreen or Joy-Con, and control Spotify and volume.
- **Live widgets** — View album art, weather, clocks, timers, and CPU, GPU, and RAM gauges.
- **Appearance** — Choose the Macro Deck, Light, or OLED Pure Black theme. Pick smooth 60 FPS, balanced 30 FPS, or reduced animations. Dim or black out the idle screen, or put the console to sleep.

<a name="screenshots"></a>

### Screenshots

<p align="center">
  <a href="docs/images/connection-and-server.jpg"><img src="docs/images/connection-and-server.jpg" alt="Connection &amp; Server" width="600"></a><br>
  <strong>Connection &amp; Server</strong>
</p>

<p align="center">
  <a href="docs/images/appearance-and-theme.jpg"><img src="docs/images/appearance-and-theme.jpg" alt="Appearance &amp; Theme" width="600"></a><br>
  <strong>Appearance &amp; Theme</strong>
</p>

<p align="center">
  <a href="docs/images/about.jpg"><img src="docs/images/about.jpg" alt="About" width="600"></a><br>
  <strong>About</strong>
</p>

### Installation

You need a Nintendo Switch running CFW with access to the Homebrew Menu and a PC running Macro Deck 3 on the same local network.

<p align="center">
  <a href="https://hb-app.store/switch/SwitchDeck"><img src="docs/images/hbappstore.png" alt="HB App Store" width="230"></a><br>
  <a href="https://hb-app.store/switch/SwitchDeck">Open in HB App Store</a>
</p>

1. For manual installation, [download the SD ZIP from GitHub Releases](https://github.com/sertay1/switchdeck/releases).
2. If you use the ZIP, copy its `switch` folder to the root of your SD card.
3. Launch **SwitchDeck** from the Homebrew Menu. The NRO should be at `SD:/switch/SwitchDeck/SwitchDeck.nro`.

### Pairing

1. Add a profile with at least one widget or action in Macro Deck on your PC.
2. On the Switch, open **Settings → Connection & Server → Search Network** to find your PC. You can also enter the IP address and port manually. Macro Deck 3 defaults to port `8193`.
3. On your PC, open **Devices → Add Device** to get a six-digit code. Enter it on the Switch and select **Connect Now**.

The pairing is saved on your SD card. If your PC gets a new address, enter it (or search for it) and select **Same Computer** under Connection & Server to keep the pairing. For Macro Deck 2, enter your server port manually and leave the code blank.

### Controls

| Input | Action |
| --- | --- |
| Touch or A | Activate a widget |
| L / R | Switch pages |
| ZL / ZR | Adjust a slider |
| B | Go back to the previous page or parent folder |
| X / − | Open Settings |
| Y | Reload the deck or reconnect |
| + | Exit the app |

### HOME Menu shortcut

Open **Settings → Update → HOME Menu Shortcut** and select **Add Shortcut** twice to start SwitchDeck directly from the HOME Menu. Start SwitchDeck from the Homebrew Menu when you do this.

- Your CFW needs signature patches (sigpatches). Without them, the shortcut appears but does not open.
- The shortcut is an unofficial title. Going online with Nintendo while it is installed may get the console banned.
- The shortcut starts the NRO on your SD card, so you do not need to add it again after an update.
- To remove it, delete the software from the HOME Menu. The NRO and your settings stay on the SD card.

### Updating

Open **Settings → Update → Check Updates**, select **Install Update**, then **Restart**. SwitchDeck downloads the new version from GitHub and checks it before replacing the old one. Your settings and pairing are kept.

This works from v1.0.2 on. To update an older version, or without an internet connection, copy the new `SwitchDeck.nro` to `SD:/switch/SwitchDeck/` and replace the old NRO.

<details>
<summary>Build from source</summary>

Install devkitPro, devkitA64, libnx, and the Switch portlibs listed in the [Makefile](Makefile). Run `make` in the devkitPro shell to build `SwitchDeck.nro`. [Test instructions](tests/README.txt).

</details>

### 🔗 Contact and Donate

#### SertAy

| Links | QR Code |
| :--- | :--- |
| **All Links:** [My Linktree](https://linktr.ee/yamanx) | <a href="https://linktr.ee/yamanx"><img src="romfs/contact_qr.png" alt="SertAy Linktree QR code" width="120"></a> |

---

<a name="tr-kurulum-ve-kullanim-rehberi"></a>

## TR - SwitchDeck ne işe yarar?

Bilgisayarındaki **Macro Deck 3** sayfalarını Switch’te aç. Oyun veya yayın sırasında makroları çalıştır, parçayı değiştir ve sesi ayarla.

- **Makrolar ve medya** — Dokunmatik ekran veya Joy-Con ile düğmeleri kullan, Spotify’ı ve ses seviyesini kontrol et.
- **Canlı widget’lar** — Albüm kapağını, hava durumunu, saati, sayaçları ve CPU, GPU, RAM göstergelerini görüntüle.
- **Görünüm** — Macro Deck, Açık veya OLED Tam Siyah temasını seç. Animasyonları akıcı (60 FPS), dengeli (30 FPS) veya azaltılmış olarak ayarla. Boşta ekranı karart, siyaha al veya konsolu uyut.

<a name="ekran-goruntuleri"></a>

### Ekran Görüntüleri

<p align="center">
  <a href="docs/images/connection-and-server.jpg"><img src="docs/images/connection-and-server.jpg" alt="Bağlantı ve Sunucu" width="600"></a><br>
  <strong>Bağlantı ve Sunucu</strong>
</p>

<p align="center">
  <a href="docs/images/appearance-and-theme.jpg"><img src="docs/images/appearance-and-theme.jpg" alt="Görünüm ve Tema" width="600"></a><br>
  <strong>Görünüm ve Tema</strong>
</p>

<p align="center">
  <a href="docs/images/about.jpg"><img src="docs/images/about.jpg" alt="Hakkında" width="600"></a><br>
  <strong>Hakkında</strong>
</p>

### Kurulum

Homebrew Menu’ye erişebilen CFW’li bir Nintendo Switch ve aynı yerel ağda Macro Deck 3 çalıştıran bir bilgisayar gerekir.

<p align="center">
  <a href="https://hb-app.store/switch/SwitchDeck"><img src="docs/images/hbappstore.png" alt="HB App Store" width="230"></a><br>
  <a href="https://hb-app.store/switch/SwitchDeck">HB App Store’da aç</a>
</p>

1. Elle kurulum için [GitHub Releases’tan SD ZIP’ini indir](https://github.com/sertay1/switchdeck/releases).
2. ZIP ile kuruyorsan içindeki `switch` klasörünü SD kartın köküne kopyala.
3. Homebrew Menu’den **SwitchDeck**’i başlat. NRO’nun yolu `SD:/switch/SwitchDeck/SwitchDeck.nro` olmalı.

### Eşleştirme

1. Bilgisayarda Macro Deck’e bir profil ve en az bir widget veya eylem ekle.
2. Switch’te **Ayarlar → Bağlantı & Sunucu → Ağda Ara** ile bilgisayarını bul. IP adresini ve portu elle de girebilirsin. Macro Deck 3’ün varsayılan portu `8193`.
3. Bilgisayarda **Cihazlar → Cihaz Ekle** bölümünden altı haneli kod al. Switch’e girip **Şimdi Bağlan**’a bas.

Eşleştirme SD kartta saklanır. Bilgisayarın adresi değişirse yeni adresi gir veya ağda ara, sonra Bağlantı & Sunucu bölümünde **Aynı Bilgisayar**’ı seçerek eşleştirmeyi koru. Macro Deck 2 için sunucu portunu elle gir ve kod alanını boş bırak.

### Kontroller

| Tuş | İşlev |
| --- | --- |
| Dokunma veya A | Widget’ı çalıştır |
| L / R | Sayfa değiştir |
| ZL / ZR | Kaydırıcıyı ayarla |
| B | Önceki sayfaya veya üst klasöre dön |
| X / − | Ayarları aç |
| Y | Deck’i yenile veya yeniden bağlan |
| + | Uygulamadan çık |

### Ana menü kısayolu

SwitchDeck’i doğrudan ana menüden başlatmak için **Ayarlar → Güncelleme → Ana Menü Kısayolu** bölümünde **Kısayol Ekle**’ye iki kez bas. Bunu yaparken SwitchDeck’i Homebrew Menu’den başlatmış ol.

- CFW’de imza yamaları (sigpatches) kurulu olmalı. Yoksa kısayol görünür ama açılmaz.
- Kısayol resmî olmayan bir başlıktır. Kuruluyken Nintendo’ya çevrimiçi bağlanmak konsolun banlanmasına yol açabilir.
- Kısayol SD karttaki NRO’yu başlatır, bu yüzden güncellemeden sonra yeniden eklemen gerekmez.
- Kaldırmak için yazılımı ana menüden sil. NRO ve ayarların SD kartta kalır.

### Güncelleme

**Ayarlar → Güncelleme → Güncellemeleri Denetle**’ye bas, ardından **Güncellemeyi Kur** ve **Yeniden Başlat**’ı seç. SwitchDeck yeni sürümü GitHub’dan indirir ve eskisiyle değiştirmeden önce denetler. Ayarların ve eşleştirmen korunur.

Bu özellik v1.0.2 ile başlar. Daha eski bir sürümü güncellemek için veya internet yoksa yeni `SwitchDeck.nro` dosyasını `SD:/switch/SwitchDeck/` klasörüne kopyalayıp eski NRO’nun üzerine yaz.

<details>
<summary>Kaynak koddan derleme</summary>

devkitPro, devkitA64, libnx ve [Makefile](Makefile)’daki Switch portlibs paketlerini kur. devkitPro kabuğunda `make` komutuyla `SwitchDeck.nro` oluştur. [Test talimatları](tests/README.txt).

</details>

### 🔗 İletişim ve Bağış

#### SertAy

| Linkler | QR Kod |
| :--- | :--- |
| **Tüm Linkler:** [Linktree Sayfam](https://linktr.ee/yamanx) | <a href="https://linktr.ee/yamanx"><img src="romfs/contact_qr.png" alt="SertAy Linktree QR kodu" width="120"></a> |
