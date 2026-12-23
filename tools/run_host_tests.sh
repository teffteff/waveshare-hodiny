#!/usr/bin/env bash
# Přeloží a spustí všechny testy běžící na počítači. Nevyžaduje arduino-cli
# ani připojené hodiny, takže je to nejrychlejší kontrola před sestavením.
set -uo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
FIRMWARE_DIR="$ROOT_DIR/WaveshareHodiny"
SHIM_DIR="$ROOT_DIR/tools/hostshim"
BUILD_DIR="${TMPDIR:-/tmp}/waveshare-hodiny-host-tests"
CXX_BIN="${CXX:-c++}"

mkdir -p "$BUILD_DIR"

# Název testu -> zdrojové soubory firmwaru, které test potřebuje k sestavení.
# BOARD_DEFINES (pole) přidá přepínače desky; výpis i binárka pak nesou
# štítek, např. weather_forecast[lcd7].
BOARD_DEFINES=()
BOARD_LABEL=""
run_test() {
  local name="$1"
  shift
  local sources=("$ROOT_DIR/tools/test_$name.cpp" "$@")
  local label="$name$BOARD_LABEL"
  printf '%-24s ' "$label"
  if ! "$CXX_BIN" -std=c++17 -Wall -I "$SHIM_DIR" -I "$FIRMWARE_DIR" \
      ${BOARD_DEFINES[@]+"${BOARD_DEFINES[@]}"} \
      -o "$BUILD_DIR/$label" "${sources[@]}" > "$BUILD_DIR/$label.log" 2>&1; then
    echo "PŘEKLAD SELHAL"
    sed 's/^/    /' "$BUILD_DIR/$label.log"
    return 1
  fi
  if ! "$BUILD_DIR/$label" > "$BUILD_DIR/$label.out" 2>&1; then
    echo "SELHAL"
    sed 's/^/    /' "$BUILD_DIR/$label.out"
    return 1
  fi
  echo "OK"
  return 0
}

# Testy, jejichž překlad se s deskou mění (Board.h, WeatherForecast.h
# a dál přes ně), běží podruhé s -DHODINY_BOARD_LCD7=1 jako firmware 7".
# Seznam vznikl porovnáním výstupu preprocesoru s přepínačem a bez něj;
# u ostatních testů je kód pro obě desky stejný.
run_lcd7_test() {
  BOARD_DEFINES=(-DHODINY_BOARD_LCD7=1)
  BOARD_LABEL="[lcd7]"
  run_test "$@"
  local result=$?
  BOARD_DEFINES=()
  BOARD_LABEL=""
  return $result
}

failures=0
run_test wifi_provisioning "$FIRMWARE_DIR/WifiProvisioning.cpp" || failures=$((failures + 1))
run_test device_name "$FIRMWARE_DIR/DeviceName.cpp" || failures=$((failures + 1))
run_test day_night_logic "$FIRMWARE_DIR/DayNightLogic.cpp" "$FIRMWARE_DIR/Astronomy.cpp" || failures=$((failures + 1))
run_test astronomy "$FIRMWARE_DIR/Astronomy.cpp" || failures=$((failures + 1))
run_test screen_schedule "$FIRMWARE_DIR/ScreenSchedule.cpp" "$FIRMWARE_DIR/Astronomy.cpp" || failures=$((failures + 1))
run_test semver "$FIRMWARE_DIR/SemVer.cpp" || failures=$((failures + 1))
OTA_SOURCES=("$FIRMWARE_DIR/OtaMetadata.cpp" "$FIRMWARE_DIR/SemVer.cpp" "$FIRMWARE_DIR/JsonScan.cpp")
run_test ota_metadata "${OTA_SOURCES[@]}" || failures=$((failures + 1))
run_lcd7_test ota_metadata "${OTA_SOURCES[@]}" || failures=$((failures + 1))
run_test ha_history "$FIRMWARE_DIR/HaHistoryBuckets.cpp" || failures=$((failures + 1))
run_test history_chart "$FIRMWARE_DIR/HistoryChart.cpp" || failures=$((failures + 1))
run_test home_control_feed "$FIRMWARE_DIR/HomeControlFeed.cpp" || failures=$((failures + 1))
run_test home_assistant_template "$FIRMWARE_DIR/HomeAssistantTemplate.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test tmep_parser "$FIRMWARE_DIR/TmepParser.cpp" || failures=$((failures + 1))
run_test home_assistant_connection_policy || failures=$((failures + 1))
run_test clock_config "$FIRMWARE_DIR/ClockConfig.cpp" || failures=$((failures + 1))
run_test value_slot_form "$FIRMWARE_DIR/ConfigurationForm.cpp" "$FIRMWARE_DIR/ClockConfig.cpp" || failures=$((failures + 1))
run_test settings_backup "$FIRMWARE_DIR/SettingsBackup.cpp" "$FIRMWARE_DIR/ClockConfig.cpp" || failures=$((failures + 1))
# Šifrování zálohy potřebuje mbedTLS 3 stejně jako firmware (brew install mbedtls@3,
# na Linuxu apt install libmbedtls-dev).
MBEDTLS_DIR="${MBEDTLS_DIR:-$(brew --prefix mbedtls@3 2>/dev/null)}"
MBEDTLS_LIB="$MBEDTLS_DIR/lib/libmbedcrypto.a"
if [[ -z "$MBEDTLS_DIR" && -f /usr/include/mbedtls/gcm.h ]]; then
  MBEDTLS_DIR=/usr
  MBEDTLS_LIB=-lmbedcrypto
fi
if [[ -n "$MBEDTLS_DIR" && -f "$MBEDTLS_DIR/include/mbedtls/gcm.h" ]]; then
  run_test settings_backup_crypto "$FIRMWARE_DIR/SettingsBackupCrypto.cpp" \
    "$FIRMWARE_DIR/SettingsBackup.cpp" "$FIRMWARE_DIR/ClockConfig.cpp" \
    "$FIRMWARE_DIR/JsonScan.cpp" -I "$MBEDTLS_DIR/include" \
    "$MBEDTLS_LIB" || failures=$((failures + 1))
else
  printf '%-24s %s\n' settings_backup_crypto "CHYBÍ mbedTLS 3 (MBEDTLS_DIR)"
  failures=$((failures + 1))
fi
run_test rss_parser "$FIRMWARE_DIR/RssParser.cpp" || failures=$((failures + 1))
run_test clock_namedays "$FIRMWARE_DIR/ClockNamedays.cpp" || failures=$((failures + 1))
run_test psram_grow_buffer "$FIRMWARE_DIR/PsramGrowBuffer.cpp" || failures=$((failures + 1))
run_test http_body_reader "$FIRMWARE_DIR/HttpBodyReader.cpp" || failures=$((failures + 1))
run_test net_poll_schedule "$FIRMWARE_DIR/NetPollSchedule.cpp" || failures=$((failures + 1))
run_test rain_viewer_index "$FIRMWARE_DIR/RainViewerIndex.cpp" || failures=$((failures + 1))
run_test weather_forecast "$FIRMWARE_DIR/WeatherForecast.cpp" || failures=$((failures + 1))
run_lcd7_test weather_forecast "$FIRMWARE_DIR/WeatherForecast.cpp" || failures=$((failures + 1))
run_test weather_forecast_layout || failures=$((failures + 1))
run_lcd7_test weather_forecast_layout || failures=$((failures + 1))
run_test weather_forecast_chart || failures=$((failures + 1))
run_lcd7_test weather_forecast_chart || failures=$((failures + 1))
run_test weather_history "$FIRMWARE_DIR/WeatherHistory.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_lcd7_test weather_history "$FIRMWARE_DIR/WeatherHistory.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test chmi_frame_names "$FIRMWARE_DIR/ChmiFrameNames.cpp" || failures=$((failures + 1))
run_test map_canvas "$FIRMWARE_DIR/MapCanvas.cpp" || failures=$((failures + 1))
run_test radar_rgb332 "$FIRMWARE_DIR/MapCanvas.cpp" || failures=$((failures + 1))
run_test plane_feed_url "$FIRMWARE_DIR/PlaneFeedUrl.cpp" || failures=$((failures + 1))
run_test rss_feed_url "$FIRMWARE_DIR/RssFeedUrl.cpp" || failures=$((failures + 1))
run_test adsb_parser "$FIRMWARE_DIR/AdsbParser.cpp" "$FIRMWARE_DIR/JsonScan.cpp" "$FIRMWARE_DIR/PlaneIcon.cpp" "$FIRMWARE_DIR/MapCanvas.cpp" || failures=$((failures + 1))
run_test plane_nearby "$FIRMWARE_DIR/PlaneNearby.cpp" || failures=$((failures + 1))
run_test night_display "$FIRMWARE_DIR/NightDisplay.cpp" || failures=$((failures + 1))
run_test vsync_timing || failures=$((failures + 1))
run_test source_health "$FIRMWARE_DIR/SourceHealth.cpp" || failures=$((failures + 1))
run_test plane_icon "$FIRMWARE_DIR/PlaneIcon.cpp" "$FIRMWARE_DIR/MapCanvas.cpp" || failures=$((failures + 1))
run_test route_parser "$FIRMWARE_DIR/RouteParser.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test agenda_parser "$FIRMWARE_DIR/AgendaParser.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test agenda_layout || failures=$((failures + 1))
run_test retro_lcd || failures=$((failures + 1))
run_test forecast_fan || failures=$((failures + 1))
run_test school_parser "$FIRMWARE_DIR/SchoolParser.cpp" "$FIRMWARE_DIR/AgendaParser.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
# Totéž s limity 7" (pět dnů, týdenní mřížka).
run_test school_parser_lcd7 "$FIRMWARE_DIR/SchoolParser.cpp" "$FIRMWARE_DIR/AgendaParser.cpp" "$FIRMWARE_DIR/JsonScan.cpp" -DHODINY_BOARD_LCD7=1 || failures=$((failures + 1))
run_test lightning_feed "$FIRMWARE_DIR/LightningFeed.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test satellite_feed "$FIRMWARE_DIR/SatelliteFeed.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test rain_alert "$FIRMWARE_DIR/RainAlert.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test push_alerts "$FIRMWARE_DIR/PushAlerts.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test display_notification "$FIRMWARE_DIR/DisplayNotification.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test weather_warnings "$FIRMWARE_DIR/WeatherWarnings.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test sky_feed "$FIRMWARE_DIR/SkyFeed.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test crash_log "$FIRMWARE_DIR/CrashLog.cpp" || failures=$((failures + 1))
run_test remote_config "$FIRMWARE_DIR/RemoteConfig.cpp" || failures=$((failures + 1))
run_test sky_render "$FIRMWARE_DIR/SkyRender.cpp" "$FIRMWARE_DIR/SkyCanvas.cpp" "$FIRMWARE_DIR/SkyFeed.cpp" "$FIRMWARE_DIR/SatelliteFeed.cpp" "$FIRMWARE_DIR/MapCanvas.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
TRAFFIC_FIXTURE="-DTRAFFIC_FIXTURE=\"$ROOT_DIR/tools/fixtures/doprava-hodiny.json\""
# Totéž promítnuté pro obdélník 7" (&w=440&h=438&shape=rect, s "map").
TRAFFIC_RECT_FIXTURE="-DTRAFFIC_RECT_FIXTURE=\"$ROOT_DIR/tools/fixtures/doprava-hodiny-rect.json\""
run_test family_news_feed "$FIRMWARE_DIR/FamilyNewsFeed.cpp" "$FIRMWARE_DIR/JsonScan.cpp" || failures=$((failures + 1))
run_test traffic_feed "$FIRMWARE_DIR/TrafficFeed.cpp" "$FIRMWARE_DIR/JsonScan.cpp" "$TRAFFIC_FIXTURE" "$TRAFFIC_RECT_FIXTURE" || failures=$((failures + 1))
RADAR_BUNDLE_FIXTURE="-DRADAR_BUNDLE_FIXTURE=\"$ROOT_DIR/tools/fixtures/radar_bundle.bin\""
run_test radar_bundle "$FIRMWARE_DIR/RadarBundle.cpp" "$RADAR_BUNDLE_FIXTURE" -lz || failures=$((failures + 1))
# Mapa dopravy píše jména míst písmem hodin, takže potřebuje kousek LVGL:
# načtení glyfů (lv_font, lv_font_fmt_txt, lv_utils) a font ClockCzechFont14.
# Ty jsou v C, proto se překládají zvlášť.
LVGL_DIR="${LVGL_DIR:-$HOME/Documents/Arduino/libraries/lvgl}"
if [[ -f "$LVGL_DIR/src/font/lv_font_fmt_txt.c" ]]; then
  LVGL_DEFS="-DLV_CONF_PATH=$FIRMWARE_DIR/ClockLvglConfig.h"
  lvgl_objects=()
  lvgl_ok=1
  for source in "$LVGL_DIR/src/font/lv_font.c" "$LVGL_DIR/src/font/lv_font_fmt_txt.c" \
      "$LVGL_DIR/src/misc/lv_utils.c" "$FIRMWARE_DIR/ClockCzechFont14.c"; do
    object="$BUILD_DIR/lvgl_$(basename "$source" .c).o"
    if ! "${CC:-cc}" -c "$LVGL_DEFS" -I "$LVGL_DIR" -I "$LVGL_DIR/.." "$source" \
        -o "$object" > "$BUILD_DIR/lvgl.log" 2>&1; then
      lvgl_ok=0
      break
    fi
    lvgl_objects+=("$object")
  done
  if [[ $lvgl_ok -eq 1 ]]; then
    run_test traffic_render "$FIRMWARE_DIR/TrafficRender.cpp" "$FIRMWARE_DIR/TrafficFeed.cpp" \
      "$FIRMWARE_DIR/MapCanvas.cpp" "$FIRMWARE_DIR/MapLabelFont.cpp" "$FIRMWARE_DIR/JsonScan.cpp" \
      "${lvgl_objects[@]}" "$LVGL_DEFS" -I "$LVGL_DIR" -I "$LVGL_DIR/.." "$TRAFFIC_FIXTURE" \
      "$TRAFFIC_RECT_FIXTURE" \
      || failures=$((failures + 1))
  else
    printf '%-24s %s\n' traffic_render "PŘEKLAD LVGL SELHAL"
    sed 's/^/    /' "$BUILD_DIR/lvgl.log"
    failures=$((failures + 1))
  fi
else
  printf '%-24s %s\n' traffic_render "CHYBÍ LVGL (LVGL_DIR)"
  failures=$((failures + 1))
fi

echo
if [[ $failures -gt 0 ]]; then
  echo "Selhalo testů: $failures"
  exit 1
fi
echo "Všechny testy prošly."
