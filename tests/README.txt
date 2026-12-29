Widget regresyon kontrolleri

Proje kökünden:
  python tests/generate.py
  g++ -std=c++17 -Itests/stubs -Iinclude -Isource tests/generated.cpp source/widget_localization.cpp source/config.cpp source/widget_gif.cpp source/animation_player.cpp -pthread -o widget-tests
  ./widget-tests

Windows'ta son komut widget-tests.exe olarak çalıştırılır. Clang++ da kullanılabilir.

Güncelleme dosyasının seçimi, denetimi ve değiştirilmesi (indirme dahil değil):
  g++ -std=c++17 -Isource -Iinclude tests/update_package_test.cpp source/update_package.cpp -o update-test
  ./update-test

Ana menü kısayolu dosyaları ("make" sonrasında; devkitPro araçlarıyla karşılaştırır):
  g++ -std=c++17 -Isource tests/shortcut_dump.cpp source/nca_builder.cpp -o shortcut-dump
  python tests/check_shortcut.py shortcut-dump SwitchDeck.nro
Bu test imzayı, başlık şifrelemesini ve konsola kurulumu doğrulamaz.

generate.py ilgili üretim fonksiyonlarını doğrudan kaynak dosyalardan alır.
Gerçek Macro Deck yanıtlarından hazırlanmış, oturum ve cihaz kimlikleri çıkarılmış
test verileri tests/fixtures altındadır. Testlere SDL veya Switch kurulumu gerekmez.

Kontroller: widget oturumu kurtarma, komut reddi ve geri bildirim, eski Spotify
kapağının temizlenmesi, kesilen ayar yazımından kurtarma; WebSocket ping yanıtı
eşleştirmesi ve gecikme süzme; eksi değerli slider aralıkları (issue #1);
yarım kalan HTTP yanıtları; GIF çözme, uzun animasyonlar; sunucu saati farkı;
kayan yazı ve kare hızı; döndürülmüş öğelere dokunma; sayfa geçmişi; ertelenmiş ayar kaydı; çeviri ve
argümanlar; hava durumu; yüzde metni; geri sayımın boşta,
çalışan ve duraklatılmış halleri; kronometre; Türkçe tarih; saat modu değişince
eski oturumun bırakılması; boşta Spotify Play yönlendirmesi; yazı hizalaması;
dikey yüzde konumu; üç göstergenin boyutu/hizası; desteklenen 12 pil/cihaz ikonu.

Sınırlar: yazı boyutları ve çizim çağrıları taklit edilir. Bu testler gerçek SDL
piksel çıktısını, Switch donanımını, Spotify/Spicetify bağlantısını veya gerçek
şarkı başlatmayı doğrulamaz. Saat oturumu testinde ağ ve profil ayrıştırıcısı
yerine küçük test karşılıkları kullanılır; test edilen güncelleme fonksiyonu
üretim kaynağından alınır.
