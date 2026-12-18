# Ambar

[English](README.md) | **Türkçe**

C11 ile sıfırdan yazılmış küçük bir SQL veritabanı motoru. Hiçbir bağımlılığı
yok, yalnızca C standart kütüphanesini kullanır.

[![CI](https://github.com/Yusuf-Tarlak/Ambar/actions/workflows/ci.yml/badge.svg)](https://github.com/Yusuf-Tarlak/Ambar/actions/workflows/ci.yml)
[![Sürüm](https://img.shields.io/github/v/release/Yusuf-Tarlak/Ambar?label=s%C3%BCr%C3%BCm)](https://github.com/Yusuf-Tarlak/Ambar/releases/latest)
![Dil](https://img.shields.io/badge/dil-C11-blue)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey)
[![Lisans](https://img.shields.io/badge/lisans-MIT-green)](LICENSE)

```
$ ./ambar shop.db
Ambar v0.1.0 - a tiny SQL engine (file: shop.db)
Type .help for help, .exit to quit.
ambar> CREATE TABLE products (id INT, name TEXT(30), price INT);
Table 'products' created.
ambar> INSERT INTO products VALUES (1, 'keyboard', 450), (2, 'mouse', 250);
OK, 2 rows inserted.
ambar> SELECT name, price FROM products WHERE price < 300;
 name  | price
-------+-------
 mouse |   250
(1 row)
```

Sözcük çözümleyici (tokenizer), ayrıştırıcı (parser), yürütücü (executor) ve
sayfalı tek dosyalık depolama biçiminin tamamı elle yazıldı. Amaç, SQLite ve
PostgreSQL gibi veritabanlarının içeride nasıl çalıştığını anlamak.

## Ambar Studio

Motor, iki ön yüzü olan bir kütüphanedir: yukarıdaki komut satırı arayüzü
(CLI) ve Ambar Studio. Ambar Studio, yine bağımlılıksız yerel bir Win32
arayüzüdür; tablo kenar çubuğu, SQL düzenleyicisi ve sonuç tablosu içerir.
Bir tabloya çift tıklayarak içine göz atabilir, F5 ile sorguyu
çalıştırabilirsiniz.

![Ambar Studio](docs/ambar-studio.png)

## İndir

Derlenmiş Windows dosyaları
[son sürüm](https://github.com/Yusuf-Tarlak/Ambar/releases/latest) sayfasında:

- `ambar-studio.exe`: Ambar Studio (grafik arayüz)
- `ambar.exe`: komut satırı arayüzü (REPL)

İkisi de 64-bit Windows 10/11 için tek başına çalışan dosyalardır: kurulum
ya da ek bir çalışma zamanı gerekmez. Dosyalar dijital olarak imzalı
olmadığı için Windows SmartScreen ilk açılışta uyarı gösterebilir (Ek bilgi,
sonra Yine de çalıştır). Linux ve macOS'ta [Derleme](#derleme) bölümündeki
gibi kaynaktan derleyin.

## Özellikler

- Etkileşimli REPL: çok satırlı komutlar, `--` yorumları, psql tarzında
  hizalı sonuç tabloları. Betikler için SQL'i stdin'den de okur.
- SQL: `CREATE TABLE`, `DROP TABLE`, çok satırlı `INSERT`, sütun seçimli ve
  `WHERE` koşullu `SELECT` (`AND` zincirleri; `=`, `!=`, `<`, `>`, `<=`,
  `>=`), `UPDATE`, `DELETE`
- Tipler: `INT` (64-bit işaretli) ve `TEXT(n)`
- Depolama: 4 KB'lık sayfalardan oluşan tek bir dosya, başlıkta tablo
  kataloğu, tablo başına bağlı sayfa listeleri, sabit boyutlu satır yuvaları
- Değişen sayfalar her komuttan sonra diske yazılır, böylece veriler yeniden
  başlatmalarda korunur
- Doğrulamadan geçemeyen çok satırlı bir `INSERT` hiçbir satır eklemez
- Meta komutlar: `.tables`, `.schema`, `.help`, `.exit`

## Derleme

Herhangi bir C11 derleyicisi yeterli. GCC ile (Linux, macOS, Windows'ta
MinGW):

```
make            # CLI: gcc -std=c11 -O2 src/*.c cli/main.c -o ambar
make test       # test paketini çalıştırır
make studio     # Ambar Studio arayüzü (yalnızca Windows/MinGW)
```

Windows'ta make yoksa `build.bat` iki dosyayı da derler.

## Kullanım

```
ambar [veritabani-dosyasi]     # varsayılan: ambar.db
```

Dosya ilk kullanımda oluşturulur. Betikler için SQL'i içeri
yönlendirebilirsiniz:

```
$ ./ambar shop.db < seed.sql
```

## Nasıl çalışıyor?

```
ön yüzler: CLI REPL (cli/) ve Ambar Studio arayüzü (gui/)
  ayrıştırıcı (lexer.c, parser.c)   SQL metni -> Statement yapısı
  yürütücü    (exec.c)              Statement -> Result (mesaj ya da tablo)
  sayfalayıcı (storage.c)           tek dosya üzerinde sayfa önbelleği
```

`src/` içindeki motor ekrana hiçbir şey yazmaz. `exec_statement()` bir
`Result` yapısını doldurur (bir mesaj ya da `SELECT` için hücre tablosu) ve
her ön yüz bunu kendi biçiminde gösterir: CLI hizalı bir ASCII tablosu
olarak, arayüz ise bir ListView olarak.

Veritabanı dosyası 8 KB'lık bir başlıkla başlar; başlıkta sihirli sayı
(magic number), sayfa sayısı ve tablo kataloğu (ad, sütunlar, ilk/son sayfa,
sıradaki rowid) bulunur. `N` numaralı veri sayfası `8192 + N * 4096` bayt
konumunda durur. Her veri sayfası bir sonraki sayfa işaretçisi, bir yuva
sayısı ve sabit boyutlu satır yuvaları tutar. Bir satır yuvasında silindi
bayrağı, rowid ve sütun verileri vardır. `DELETE` yalnızca bayrağı işaretler;
ölü alanın geri kazanılması yol haritasında.

Satır boyutu tablo başına sabittir (`TEXT(n)`, `n+1` bayt ayırır). Bu
yüzden ekleme son sayfanın sonuna yapılır, sayfa dolunca yeni sayfa ayrılır;
tarama ise sayfa listesinde baştan sona yürümektir.

## Sınırlamalar ve yol haritası

Şu an her sorgu tam tablo taramasıyla yanıtlanıyor. Planlanan adımlar,
kabaca sırasıyla:

- rowid üzerinde B+ağacı indeksi, ardından `PRIMARY KEY` ve ikincil indeksler
- Çökme güvenliği ve transaction'lar için write-ahead log
- `ORDER BY`, `LIMIT`, toplama fonksiyonları (`COUNT`, `SUM`)
- `JOIN`
- `NULL` değerler
- Boş sayfa listesi / `VACUUM` (silinen tablolar şu an ölü sayfa bırakıyor)
- Eşzamanlı erişim için dosya kilitleme
- Endian'dan bağımsız dosya biçimi

## Testler

`tests/run_tests.sh` tüm akışı uçtan uca çalıştırır: DDL, DML, hata
yönetimi, çok sayfalı tablolar ve süreç yeniden başlatmaları arasında
kalıcılık. CI bu testleri Linux ve Windows'ta çalıştırır.

## Lisans

[MIT](LICENSE) (c) 2026 Yusuf Tarlak
