/**
 * @file test_suites.hpp
 *
 * The suites, for test_runner.cpp to call.
 *
 * Each file used to have a main() of its own, because PlatformIO builds one
 * binary per test directory. IDF's unity app is one binary, so each file
 * declares its RUN_TEST list here instead and the runner owns UNITY_BEGIN and
 * UNITY_END.
 */
#ifndef TEST_SUITES_HPP
#define TEST_SUITES_HPP

void test_backlight_control_run(void);
void test_beeper_mixer_run(void);
void test_beeper_seq_run(void);
void test_ble_beacon_run(void);
void test_config_fields_run(void);
void test_config_file_run(void);
void test_event_parse_run(void);
void test_frame_stats_run(void);
void test_ha_discovery_run(void);
void test_ha_model_run(void);
void test_ha_notify_run(void);
void test_ha_view_stream_run(void);
void test_ha_visibility_run(void);
void test_work_buf_run(void);
void test_icon_png_run(void);
void test_icon_night_run(void);
void test_icon_quantize_run(void);
void test_icon_set_run(void);
void test_image_decode_run(void);
void test_ds18b20_run(void);
void test_item_setters_run(void);
void test_mdns_query_run(void);
void test_multipart_run(void);
void test_openhab_color_run(void);
void test_port_ntp_run(void);
void test_item_state_run(void);
void test_item_urls_run(void);
void test_json_squeeze_run(void);
void test_outputs_run(void);
void test_pin_code_run(void);
void test_sitemap_list_run(void);
void test_sitemap_parse_run(void);
void test_testif_parse_run(void);
void test_ui_beep_chimes_run(void);
void test_ui_beep_tunes_run(void);
void test_ui_geometry_run(void);
void test_touch_cal_run(void);
void test_ui_theme_run(void);
void test_webui_api_run(void);

#endif /* TEST_SUITES_HPP */
