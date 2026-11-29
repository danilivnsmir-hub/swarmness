# Swarmness

*[English →](README.en.md)*

**Гитарный процессор в виде плагина: усилители и кабинеты, фузз, овердрайв, питч и октавы, модуляция, дилей, реверб и тюнер в одной цепочке.** Заточен под тяжёлую музыку, но умеет и чистый звук.

VST3 · AU · Standalone — macOS (Apple Silicon и Intel), Windows, Linux. Бесплатно, с открытым кодом.

### [⬇ Скачать](https://github.com/danilivnsmir-hub/swarmness/releases)

![Swarmness](docs/screenshot-rig.png)

<details>
<summary>Ещё скриншоты</summary>

![HONEY — компрессор](docs/screenshot-honey.png)
![HIVE — гармонии и повторы](docs/screenshot-hive.png)
![SHIFT — питч-шифтер](docs/screenshot-shift.png)
![HAUNT — дилей](docs/screenshot-delay.png)
![CRYPT — реверб](docs/screenshot-crypt.png)
![Тюнер](docs/screenshot-tuner.png)

</details>

## Что внутри

Тринадцать блоков в одной цепочке. Порядок меняется перетаскиванием плиток.

| Блок | Что делает |
|---|---|
| **HONEY** | компрессор-сустейнер |
| **SMOKE** | фузз |
| **SHIFT** | питч-шифтер на футсвичах: октавы вниз и вверх, «ныряния» |
| **HIVE** | гармонии и повторы со сдвигом высоты |
| **WASP** | овердрайв / бустер, четыре характера |
| **AMP** | три усилителя (CLEAN, CRUNCH, LEAD) и ваши NAM-захваты; два рига A/B |
| **CAB** | кабинеты с микрофоном или ваши IR |
| **SWARM** | хорус, флэнжер, фэйзер, вибе, ротари |
| **WINGS** | тремоло, ритмический фильтр, статтер |
| **COMB** · **CARVE** | графический и параметрический эквалайзеры |
| **HAUNT** | дилей: цифровой, лента, аналог, реверс |
| **CRYPT** | реверб: комната, пластина, зал, пружина, шиммер, свой IR |

Плюс лупер, тюнер, четыре сцены на пресет, четыре футсвича, MIDI learn и около ста пресетов.

## Установка

**macOS.** Откройте `Swarmness-…-macOS-Universal.pkg`. Плагин ставится в `/Library/Audio/Plug-Ins`. Сборки не нотаризованы Apple, поэтому macOS может не дать открыть установщик. Тогда откройте **Системные настройки → Конфиденциальность и безопасность** и нажмите **«Всё равно открыть»**.

Или снимите карантин в Терминале: первая строка — для установщика (до запуска), вторая — для уже установленного плагина, если DAW его не загружает.

```bash
xattr -dr com.apple.quarantine ~/Downloads/Swarmness-*.pkg
sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/VST3/Swarmness.vst3 /Library/Audio/Plug-Ins/Components/Swarmness.component /Applications/Swarmness.app
```

**Windows.** Запустите `Swarmness-…-Windows-x64-Setup.exe`. VST3 ставится в `C:\Program Files\Common Files\VST3`. В приложении есть ASIO: **Options → Audio/MIDI Settings**.

**Linux.** Распакуйте `Swarmness-Linux-x64.zip`: `Swarmness.vst3` положите в `~/.vst3/`, приложение — куда удобно.

После установки пересканируйте плагины в DAW. Без DAW можно играть в приложении **Swarmness** (Standalone).

## С чего начать

- **Пресеты.** Стрелки в шапке листают пресеты, клик по имени открывает браузер. Начните с категории **Start here**.
- **Сцены A–D** — разные звуки одного пресета (куплет, припев, соло…). Двойной клик по сцене переименовывает её.
- **Футсвичи.** **SHIFT A / B** сдвигают высоту, **VENOM** и **STING** включают то, что вы им назначите (правый клик по футсвичу). **MOMENTARY / LATCH** решает, работают ли они, пока нажаты, или до следующего нажатия.
- **Цепочка.** Клик по плитке открывает страницу блока, перетаскивание меняет порядок, клик по индикатору на плитке включает и выключает блок.
- **?** в шапке — режим подсказок: нажмите на любую ручку, и вы увидите, что она делает.
- **Отмена.** Стрелки в шапке, **Cmd/Ctrl+Z**.
- **TUNE** — тюнер.
- **MIDI.** Правый клик по ручке или кнопке → **MIDI Learn**, затем нажмите педаль или покрутите контроллер.
- **NAM и IR.** Перетащите `.nam` на страницу AMP, а `.wav` — на страницу CAB.

## Требования

- macOS 10.15 или новее;
- Windows 10/11, 64-bit;
- Linux x64.

Нужна любая DAW с VST3 или AU — или запуск как отдельного приложения.

## Поддержать

Swarmness бесплатен. Если он вам пригодился, проект можно поддержать на [Boosty](https://boosty.to/insectaudio).

## Исходный код

Swarmness — свободная программа с открытым кодом под лицензией [GNU GPL v3](LICENSE) (или более поздней версии): её можно изучать, менять и распространять на тех же условиях. Полное руководство и устройство проекта — в [docs/manual.md](docs/manual.md).

Сборка: CMake ≥ 3.22 и компилятор C++17 (Visual Studio 2022, Xcode 15+ или GCC 11+). JUCE и остальные зависимости скачиваются сами.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Swarmness_VST3 Swarmness_Standalone
```

Готовые файлы — в `build/Swarmness_artefacts/Release/`. На macOS добавьте цель `Swarmness_AU`. Для ASIO в Windows-версии укажите папку ASIO SDK: `-DSWARMNESS_ASIO_SDK=<папка>`.

## Лицензия

© 2026 Insect Software — имя, под которым автор выпускает Swarmness. Распространяется по [GNU GPL v3](LICENSE) или более поздней версии, без каких-либо гарантий. Компоненты сторонних авторов — в [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

ASIO is a trademark of Steinberg Media Technologies GmbH, registered in Europe and other countries.
