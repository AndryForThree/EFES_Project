#include "App.h"
#include "../BUTTON/button.h"
#include "CAN_Protocol.h"
#include "SteeringResponse.h"
#include "UI_can.h"
#include "UI_module.h"
#include "FlashAssetManager.h"
#include "FlashRingManager.h"
#include "main.h"
#include "adc.h"
#include "EFES_ADC.h"
#include "music.h"
#include "Banner.h"
#include "LED_HumanSide.h"
#include <stddef.h>

// Version of the persistent record format, change it when the saved layout
// changes so records written by older firmware are discarded
#define APP_PERSISTENT_VERSION	7

// Persistent record layout, kept in sync with APP_PERSISTENT_VERSION
typedef struct {
	uint32_t				version;
	App_Settings			settings;
	SteeringSensor_Calib	steering_calib;
	ActuatorCalib_Calib		steer_actuator_calib;
} App_Persistent;

static App_View app_view;
static App_Settings app_settings;
static App_Persistent persistent_snapshot;
static bool persistent_dirty;
static bool persistent_ready;

enum {
	APP_SOUND_PRIORITY_STARTUP = 0,
	APP_SOUND_PRIORITY_UI = 1,
	APP_SOUND_PRIORITY_DRIVE = 2,
	APP_SOUND_PRIORITY_WARNING = 3,
	APP_SOUND_PRIORITY_CRITICAL = 4
};

// Fault banners, errors first then warnings
static const struct {
	App_Fault		fault;
	Banner_Severity	severity;
	const char*		text;
} fault_banners[] = {
	{ APP_FAULT_BOTH,			BANNER_ERROR,	"Both channel readings are compromised" },
	{ APP_FAULT_PLAUSIBILITY,	BANNER_ERROR,	"Channel readings are implausible" },
	{ APP_FAULT_SENSOR_STALE,	BANNER_ERROR,	"Steering wheel angle is not updating" },
	{ APP_FAULT_ROAD,			BANNER_ERROR,	"Road Side is not responding, road wheels are not steered" },
	{ APP_FAULT_ACTUATOR,		BANNER_ERROR,	"Steering actuator fault, road wheels cannot be moved" },
	{ APP_FAULT_INTERLOCK,		BANNER_ERROR,	"Interlock is open, road wheels cannot be moved" },
	{ APP_FAULT_SPEED,			BANNER_ERROR,	"Vehicle speed reading is not valid" },
	{ APP_FAULT_SUPPLY_ERROR,	BANNER_ERROR,	"Supply voltage is too low" },
	{ APP_FAULT_SUPPLY_OVER,	BANNER_ERROR,	"Supply voltage is too high" },
	{ APP_FAULT_MOTOR_SUPPLY,	BANNER_ERROR,	"Motor supply is too low, road wheels cannot be moved" },
	{ APP_FAULT_CHANNEL_A,		BANNER_WARNING,	"Channel A reading is compromised" },
	{ APP_FAULT_CHANNEL_B,		BANNER_WARNING,	"Channel B reading is compromised" },
	{ APP_FAULT_SUPPLY_WARNING,	BANNER_WARNING,	"Supply voltage is low" }
};

static uint16_t active_faults;
static SteeringSensor_Calib app_calib;
static SteeringSensor_CalibState last_calib_state;
static ActuatorCalib_Calib app_actuator_calib;

// Temporary demo: raise one example banner every ten seconds
#define APP_BANNER_DEMO		0
#define APP_BANNER_DEMO_MS	10000


// Supply voltage measurement period
#define APP_SUPPLY_PERIOD_MS	100

// Input supply divider: R_top = 84.5k, R_bottom = 10k, ratio 9.45
// The ADC voltage is in mV and the supply is shown in tenths of a volt
#define APP_SUPPLY_RATIO_NUMERATOR		945
#define APP_SUPPLY_RATIO_DENOMINATOR	10000

// Alive LED blink period
#define APP_LED_ALIVE_PERIOD_MS	1000

// Steering request transmission period
#define APP_CAN_STEERING_PERIOD_MS	10

// Road Side settings transmission period while need_settings is true
#define APP_CAN_SETTINGS_PERIOD_MS	100

// Road feedback transmission period and stale deadline, 2.5 times the period
#define APP_CAN_ROAD_PERIOD_MS		10
#define APP_CAN_ROAD_STALE_MS		((APP_CAN_ROAD_PERIOD_MS * 5 + 1) / 2)

// Settings edit steps for the steering response parameters
#define APP_STEERING_WHEEL_STEP_DECI_DEG	50
#define APP_STEERING_ROAD_STEP_DECI_DEG		10
#define APP_STEERING_TAU_STEP_MS			20

// Last road feedback decoded from the CAN bus
static CAN_Protocol_RoadFeedbackData can_road_feedback;

// Supply voltage ADC signals
static ADC_Signal supply_reference_signal = {
	.adc = &hadc1,
	.rank = ADC_RANK_1,
	.channel = ADC_CHANNEL_VREFINT
};
static ADC_Signal supply_signal = {
	.adc = &hadc2,
	.rank = ADC_RANK_1,
	.channel = ADC_CHANNEL_12
};
static uint32_t supply_next_ms;

// Steering response request state and filter timing
static bool steering_request_valid;
static App_DriveMode steering_last_mode;
static uint32_t steering_last_update_ms;
static bool steering_update_paused;
static uint32_t steering_request_tx_ms;

// Last values sent to the Road Side, to detect setting changes
typedef struct {
	bool		valid;
	int32_t		motor_p;
	int32_t		motor_i;
	int32_t		motor_d;
	int32_t		motor_window;
	int32_t		motor_current_limit_mA;
	int32_t		motor_supply_min_deci_volt;
	int32_t		max_road_deci_deg;
	int32_t		step_duration_ms;
} Settings_Sent;

static Settings_Sent settings_sent;
static uint32_t settings_tx_ms;


// =======================================================================
// Define all PARAMETERS of the App
// =======================================================================
static const App_Parameter parameter_refresh = {
	.value		= &app_settings.UI_refresh_period_ms,
	.minimum	= APP_REFRESH_MIN_MS,
	.maximum	= APP_REFRESH_MAX_MS,
	.step		= APP_REFRESH_STEP_MS,
	.unit		= "ms"
};

static const App_Parameter parameter_developer_mode = {
	.value		= &app_settings.developer_mode,
	.minimum	= 0,
	.maximum	= 1,
	.step		= 1,
	.unit		= ""
};

static const App_Parameter parameter_led_brightness = {
	.value		= &app_settings.led_brightness,
	.minimum	= APP_LED_BRIGHTNESS_MIN,
	.maximum	= APP_LED_BRIGHTNESS_MAX,
	.step		= APP_LED_BRIGHTNESS_STEP,
	.unit		= "%"
};

static const App_Parameter parameter_speaker_volume = {
	.value		= &app_settings.speaker_volume,
	.minimum	= APP_SPEAKER_VOLUME_MIN,
	.maximum	= APP_SPEAKER_VOLUME_MAX,
	.step		= APP_SPEAKER_VOLUME_STEP,
	.unit		= "%"
};

static const App_Parameter parameter_startup_effects = {
	.value		= &app_settings.startup_effects,
	.minimum	= 0,
	.maximum	= 1,
	.step		= 1,
	.unit		= ""
};

static const App_Parameter parameter_steering_max_wheel = {
	.value		= &app_settings.steering_max_wheel_deci_deg,
	.minimum	= STEERING_RESPONSE_MAX_WHEEL_MIN_DECI_DEG,
	.maximum	= STEERING_RESPONSE_MAX_WHEEL_MAX_DECI_DEG,
	.step		= APP_STEERING_WHEEL_STEP_DECI_DEG,
	.unit		= "deg",
	.decimal_places = 1
};

static const App_Parameter parameter_steering_max_road = {
	.value		= &app_settings.steering_max_road_deci_deg,
	.minimum	= STEERING_RESPONSE_MAX_ROAD_MIN_DECI_DEG,
	.maximum	= STEERING_RESPONSE_MAX_ROAD_MAX_DECI_DEG,
	.step		= APP_STEERING_ROAD_STEP_DECI_DEG,
	.unit		= "deg",
	.decimal_places = 1
};

static const App_Parameter parameter_steering_eco_tau = {
	.value		= &app_settings.steering_eco_tau_ms,
	.minimum	= STEERING_RESPONSE_TAU_MIN_MS,
	.maximum	= STEERING_RESPONSE_TAU_MAX_MS,
	.step		= APP_STEERING_TAU_STEP_MS,
	.unit		= "ms"
};

static const App_Parameter parameter_steering_normal_tau = {
	.value		= &app_settings.steering_normal_tau_ms,
	.minimum	= STEERING_RESPONSE_TAU_MIN_MS,
	.maximum	= STEERING_RESPONSE_TAU_MAX_MS,
	.step		= APP_STEERING_TAU_STEP_MS,
	.unit		= "ms"
};

static const App_Parameter parameter_steering_sport_tau = {
	.value		= &app_settings.steering_sport_tau_ms,
	.minimum	= STEERING_RESPONSE_TAU_MIN_MS,
	.maximum	= STEERING_RESPONSE_TAU_MAX_MS,
	.step		= APP_STEERING_TAU_STEP_MS,
	.unit		= "ms"
};

static const App_Parameter parameter_supply_warning = {
	.value		= &app_settings.supply_warning_deci_volt,
	.minimum	= APP_SUPPLY_THRESHOLD_MIN_DECI_VOLT,
	.maximum	= APP_SUPPLY_THRESHOLD_MAX_DECI_VOLT,
	.step		= APP_SUPPLY_THRESHOLD_STEP_DECI_VOLT,
	.unit		= "V",
	.decimal_places = 1
};

static const App_Parameter parameter_supply_error = {
	.value		= &app_settings.supply_error_deci_volt,
	.minimum	= APP_SUPPLY_THRESHOLD_MIN_DECI_VOLT,
	.maximum	= APP_SUPPLY_THRESHOLD_MAX_DECI_VOLT,
	.step		= APP_SUPPLY_THRESHOLD_STEP_DECI_VOLT,
	.unit		= "V",
	.decimal_places = 1
};

static const App_Parameter parameter_supply_over = {
	.value		= &app_settings.supply_over_deci_volt,
	.minimum	= APP_SUPPLY_OVER_MIN_DECI_VOLT,
	.maximum	= APP_SUPPLY_OVER_MAX_DECI_VOLT,
	.step		= APP_SUPPLY_OVER_STEP_DECI_VOLT,
	.unit		= "V",
	.decimal_places = 1
};

static const App_Parameter parameter_motor_p = {
	.value		= &app_settings.motor_p,
	.minimum	= APP_MOTOR_P_MIN,
	.maximum	= APP_MOTOR_P_MAX,
	.step		= APP_MOTOR_P_STEP,
	.unit		= ""
};

static const App_Parameter parameter_motor_i = {
	.value		= &app_settings.motor_i,
	.minimum	= APP_MOTOR_I_MIN,
	.maximum	= APP_MOTOR_I_MAX,
	.step		= APP_MOTOR_I_STEP,
	.unit		= ""
};

static const App_Parameter parameter_motor_d = {
	.value		= &app_settings.motor_d,
	.minimum	= APP_MOTOR_D_MIN,
	.maximum	= APP_MOTOR_D_MAX,
	.step		= APP_MOTOR_D_STEP,
	.unit		= ""
};

static const App_Parameter parameter_motor_window = {
	.value		= &app_settings.motor_window,
	.minimum	= APP_MOTOR_WINDOW_MIN,
	.maximum	= APP_MOTOR_WINDOW_MAX,
	.step		= APP_MOTOR_WINDOW_STEP,
	.unit		= ""
};

static const App_Parameter parameter_motor_current = {
	.value		= &app_settings.motor_current_limit_mA,
	.minimum	= APP_MOTOR_CURRENT_MIN,
	.maximum	= APP_MOTOR_CURRENT_MAX,
	.step		= APP_MOTOR_CURRENT_STEP,
	.unit		= "mA"
};

static const App_Parameter parameter_motor_supply_min = {
	.value		= &app_settings.motor_supply_min_deci_volt,
	.minimum	= APP_MOTOR_SUPPLY_MIN_MIN,
	.maximum	= APP_MOTOR_SUPPLY_MIN_MAX,
	.step		= APP_MOTOR_SUPPLY_MIN_STEP,
	.unit		= "V",
	.decimal_places = 1
};

static const App_Parameter parameter_calib_step_start = {
	.value		= &app_settings.calib_step_start_ms,
	.minimum	= APP_CALIB_STEP_START_MIN,
	.maximum	= APP_CALIB_STEP_START_MAX,
	.step		= 1,
	.unit		= "ms"
};

static const App_Parameter parameter_calib_step_increment = {
	.value		= &app_settings.calib_step_increment_ms,
	.minimum	= APP_CALIB_STEP_INCREMENT_MIN,
	.maximum	= APP_CALIB_STEP_INCREMENT_MAX,
	.step		= APP_CALIB_STEP_INCREMENT_STEP,
	.unit		= "ms"
};

// =======================================================================
// Define the whole MENU of the settings of the App
// =======================================================================
static const App_Menu menu_setting_topLevel;
static const App_Menu menu_ui;
static const App_Menu menu_display;
static const App_Menu menu_led;
static const App_Menu menu_speaker;
static const App_Menu menu_steering;
static const App_Menu menu_motor;
static const App_Menu menu_supply;
static const App_Menu menu_calib;
static void App_StartSteeringCalib(void);
static void App_StartActuatorCalib(void);


static const App_MenuItem settings_items[] = {
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_ui
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_steering
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_motor
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_supply
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_calib
	}
};

static const App_MenuItem ui_items[] = {
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_display
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_led
	},
	{
		.type = APP_ITEM_SUBMENU,
		.submenu = &menu_speaker
	},
	{
		.label = "Startup Effects",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_startup_effects
	}
};

static const App_MenuItem display_items[] = {
	{
		.label = "Refresh period",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_refresh
	},
	{
		.label = "Developer Mode",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_developer_mode
	}
};

static const App_MenuItem led_items[] = {
	{
		.label = "Brightness",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_led_brightness
	}
};

static const App_MenuItem speaker_items[] = {
	{
		.label = "Volume",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_speaker_volume
	}
};

static const App_MenuItem steering_items[] = {
	{
		.label = "Max wheel angle",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_steering_max_wheel
	},
	{
		.label = "Max road angle",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_steering_max_road
	},
	{
		.label = "ECO response",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_steering_eco_tau
	},
	{
		.label = "Normal response",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_steering_normal_tau
	},
	{
		.label = "Sport response",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_steering_sport_tau
	}
};

static const App_MenuItem motor_items[] = {
	{
		.label = "P gain",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_motor_p
	},
	{
		.label = "I gain",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_motor_i
	},
	{
		.label = "D gain",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_motor_d
	},
	{
		.label = "D window",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_motor_window
	},
	{
		.label = "Current limit",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_motor_current
	},
	{
		.label = "Supply min",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_motor_supply_min
	}
};

static const App_MenuItem supply_items[] = {
	{
		.label = "Warning threshold",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_supply_warning
	},
	{
		.label = "Error threshold",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_supply_error
	},
	{
		.label = "Overvoltage threshold",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_supply_over
	}
};

static const App_MenuItem calib_items[] = {
	{
		.label = "Steering Wheel",
		.type = APP_ITEM_ACTION,
		.action = App_StartSteeringCalib
	},
	{
		.label = "Road Side",
		.type = APP_ITEM_ACTION,
		.action = App_StartActuatorCalib
	},
	{
		.label = "Step start",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_calib_step_start
	},
	{
		.label = "Step increment",
		.type = APP_ITEM_PARAMETER,
		.parameter = &parameter_calib_step_increment
	}
};

static const App_Menu menu_setting_topLevel = {
	"Settings",
	NULL,
	settings_items,
	sizeof(settings_items) / sizeof(settings_items[0])
};

static const App_Menu menu_ui = {
	"UI",
	&menu_setting_topLevel,
	ui_items,
	sizeof(ui_items) / sizeof(ui_items[0])
};

static const App_Menu menu_display = {
	"Display",
	&menu_ui,
	display_items,
	sizeof(display_items) / sizeof(display_items[0])
};

static const App_Menu menu_led = {
	"LED",
	&menu_ui,
	led_items,
	sizeof(led_items) / sizeof(led_items[0])
};

static const App_Menu menu_speaker = {
	"Speaker",
	&menu_ui,
	speaker_items,
	sizeof(speaker_items) / sizeof(speaker_items[0])
};

static const App_Menu menu_steering = {
	"Steering Response",
	&menu_setting_topLevel,
	steering_items,
	sizeof(steering_items) / sizeof(steering_items[0])
};

static const App_Menu menu_motor = {
	"Motor",
	&menu_setting_topLevel,
	motor_items,
	sizeof(motor_items) / sizeof(motor_items[0])
};

static const App_Menu menu_supply = {
	"Supply",
	&menu_setting_topLevel,
	supply_items,
	sizeof(supply_items) / sizeof(supply_items[0])
};

static const App_Menu menu_calib = {
	"Calibration",
	&menu_setting_topLevel,
	calib_items,
	sizeof(calib_items) / sizeof(calib_items[0])
};


// =======================================================================
// Private handlers
// =======================================================================

// Private handlers prototypes
static void App_MenuBack(void);
static void App_HandleNavigationButton(button_event_t event);
static void App_HandleSettingsButton(button_event_t event);
static void App_HandleCanButton(button_event_t event);
static bool App_EditStep(const App_Parameter *parameter, button_id_e button);
static void App_EditRepeatStart(button_id_e button);
static void App_EditRepeatProcess(void);
static bool App_SensorUsable(void);
static bool App_SpeedUsable(void);
static void App_SupplyUpdate(void);
static int32_t App_SteeringTimeConstant(App_DriveMode mode);
static void App_UpdateSteeringValidity(bool sensor_usable, bool speed_usable);
static void App_SteeringUpdate(void);
static void App_CAN_SendSteeringRequest(void);
static void App_ActuatorCalibUpdate(void);
static void App_ActuatorCalibStep(void);
static void App_ActuatorCalibRepeatStart(void);
static void App_ActuatorCalibRepeatProcess(void);
static bool App_HasErrorFault(void);
static bool App_HasWarningFault(void);
static bool App_DriveReady(void);
static void App_ApplyUISettings(void);
static void App_LEDUpdate(void);

// Auto-repeat state of a held LEFT/RIGHT while editing a parameter
static struct {
	bool		active;
	button_id_e	button;
	uint32_t	last_ms;
} edit_repeat;

// Auto-repeat state of a held LEFT/RIGHT during Road Side calibration
static struct {
	bool		active;
	uint32_t	last_ms;
} actuator_calib_repeat;


// Apply a BACK to the Menu, move to the higher level menu page!
static void App_MenuBack(void) {
	// Check that a parent menu page is available, and if not, just exit the Menu Navigation!
	if (app_view.menu->parent == NULL) {
		app_view.menu_mode = APP_MENU_CLOSED;
		return;
	}

	const App_Menu* child = app_view.menu;
	app_view.menu = child->parent;	// Move to the parent of current menu page
	
	// Find in the parent menu, the item I was previosuly in, so I can start from there the exploration of the parent menu!
	const App_Menu* parent = app_view.menu;
	for (uint8_t i = 0; i < parent->item_count; i++) {
		if (parent->items[i].type == APP_ITEM_SUBMENU && parent->items[i].submenu == child) {
			app_view.selected_item = i;
			break;
		}
	}
}


static void App_HandleNavigationButton(button_event_t event) {	
	// Long press of OK Button (if not inside settings), returns to home
	if (event.buttonID == BUTTON_OK && event.type == BUTTON_LONG_PRESS) {
		app_view.page = APP_PAGE_HOME;
		return;
	}

	// Any other long press in Page Navigation is ignored
	if (event.type != BUTTON_SHORT_PRESS) {
		return;
	}

	// In Page Navigation, the horizontal buttons move through the pages
	// and wrap around at both ends
	if (event.buttonID == BUTTON_RIGHT) {
		// BUTTON RIGHT short press --> Show next page
		if (app_view.page == APP_PAGE_COUNT - 1) {
			app_view.page = APP_PAGE_HOME;
		} else {
			app_view.page++;
		}
	} else if (event.buttonID == BUTTON_LEFT) {
		// BUTTON LEFT short press --> Show previous page
		if (app_view.page == APP_PAGE_HOME) {
			app_view.page = APP_PAGE_COUNT - 1;
		} else {
			app_view.page--;
		}
	}
}

static bool App_EditStep(const App_Parameter *parameter, button_id_e button) {
	if (button == BUTTON_RIGHT) {
		// Increment the selected parameter by the selected step value
		if (app_view.edit_value <= parameter->maximum - parameter->step) {
			app_view.edit_value += parameter->step;
			return true;
		}
	} else if (button == BUTTON_LEFT) {
		// Decrement the selected parameter by the selected step value
		if (app_view.edit_value >= parameter->minimum + parameter->step) {
			app_view.edit_value -= parameter->step;
			return true;
		}
	}
	return false;
}

// The long press starts the repetition, applying the first step immediately
static void App_EditRepeatStart(button_id_e button) {
	const App_MenuItem *item = &app_view.menu->items[app_view.selected_item];
	edit_repeat.active = true;
	edit_repeat.button = button;
	edit_repeat.last_ms = HAL_GetTick();
	if (!App_EditStep(item->parameter, button)) {
		music_play(MUSIC_SOUND_DENY, APP_SOUND_PRIORITY_UI, false, 0);
	}
}

// Called every superloop: repeat the step while the button stays pressed
static void App_EditRepeatProcess(void) {
	if (!edit_repeat.active) {
		return;
	}

	// Leaving the edit mode or releasing the button stops the repetition
	if (app_view.menu_mode != APP_MENU_EDIT) {
		edit_repeat.active = false;
		return;
	}
	if (!button_getState_stable(edit_repeat.button)) {
		edit_repeat.active = false;
		return;
	}

	uint32_t now = HAL_GetTick();
	if (now - edit_repeat.last_ms < APP_EDIT_REPEAT_PERIOD_MS) {
		return;
	}

	const App_MenuItem *item = &app_view.menu->items[app_view.selected_item];
	edit_repeat.last_ms = now;
	App_EditStep(item->parameter, edit_repeat.button);
}

// Enter the selected menu item
static void App_MenuEnter(const App_MenuItem *item) {
	switch (item->type) {
		case APP_ITEM_SUBMENU:
			app_view.menu = item->submenu;	// The menu is now the selected submenu
			app_view.selected_item = 0;		// Start from the first item in this submenu
			break;

		case APP_ITEM_PARAMETER:
			app_view.edit_value = *item->parameter->value;	// Show the current value of the selected parameter to be modified!
			app_view.menu_mode = APP_MENU_EDIT;				// Set the Menu in Edit mode, so it is possible to edit the value of the parameter
			edit_repeat.active = false;						// A previous repetition must not leak into the new edit
			break;

		case APP_ITEM_ACTION:
			if (item->action == NULL) {
				break;
			}
			app_view.confirm_ok = false;					// By default, select the CANCEL option of the action
			app_view.menu_mode = APP_MENU_CONFIRM;			// Enter in the confirmation mode of the menu
			break;
	}
}

static void App_StartSteeringCalib(void) {
	if (app_view.operating.drive_mode != APP_DRIVE_PARK) {
		app_view.menu_message = "Calibration can only be run in PARK";
		app_view.menu_mode = APP_MENU_MESSAGE;
		return;
	}
	SteeringSensor_startCalib();
	app_view.steering_calib_retry = false;
	app_view.menu_mode = APP_MENU_STEERING_CALIB;
}

static void App_StartActuatorCalib(void) {
	if (app_view.operating.drive_mode != APP_DRIVE_PARK) {
		app_view.menu_message = "Calibration can only be run in PARK";
		app_view.menu_mode = APP_MENU_MESSAGE;
		return;
	}
	if (app_view.road.need_settings) {
		app_view.menu_message = "Road Side is waiting for settings";
		app_view.menu_mode = APP_MENU_MESSAGE;
		return;
	}
	ActuatorCalib_startCalib();
	app_view.actuator_calib_retry = false;
	app_view.actuator_calib_level = 0;
	app_view.actuator_calib_step_right = false;
	app_view.actuator_calib_step_ms = (uint16_t)app_settings.calib_step_start_ms;
	app_view.menu_mode = APP_MENU_ACTUATOR_CALIB;
}

static void App_ActuatorCalibStep(void) {
	if (app_view.actuator_calib_step_right) {
		ActuatorCalib_requestStepRX();
	} else {
		ActuatorCalib_requestStepLX();
	}
}

static void App_ActuatorCalibRepeatStart(void) {
	actuator_calib_repeat.active = true;
	actuator_calib_repeat.last_ms = HAL_GetTick();
	App_ActuatorCalibStep();
}

static void App_ActuatorCalibRepeatProcess(void) {
	if (!actuator_calib_repeat.active) {
		return;
	}

	if (app_view.menu_mode != APP_MENU_ACTUATOR_CALIB) {
		actuator_calib_repeat.active = false;
		return;
	}
	if (ActuatorCalib_getState() != ACTUATOR_CALIB_CENTERING) {
		actuator_calib_repeat.active = false;
		return;
	}
	if (!button_getState_stable(BUTTON_OK)) {
		actuator_calib_repeat.active = false;
		return;
	}

	uint32_t now = HAL_GetTick();
	if (now - actuator_calib_repeat.last_ms < APP_ACTUATOR_CALIB_REPEAT_PERIOD_MS) {
		return;
	}

	actuator_calib_repeat.last_ms = now;
	App_ActuatorCalibStep();
}

static void App_HandleSettingsButton(button_event_t event) {
	if (app_view.menu_mode == APP_MENU_MESSAGE) {
		if (event.type == BUTTON_SHORT_PRESS && event.buttonID == BUTTON_OK) {
			app_view.menu_mode = APP_MENU_LIST;
		}
		return;
	}

	if (app_view.menu_mode == APP_MENU_ACTUATOR_CALIB) {
		const ActuatorCalib_State state = ActuatorCalib_getState();
		if (	state == ACTUATOR_CALIB_READY	||
				state == ACTUATOR_CALIB_FAILED) {
			if (event.type != BUTTON_SHORT_PRESS) {
				return;
			}
			if (event.buttonID == BUTTON_LEFT) {
				app_view.actuator_calib_retry = false;
			} else if (event.buttonID == BUTTON_RIGHT) {
				app_view.actuator_calib_retry = true;
			} else if (event.buttonID == BUTTON_OK) {
				if (app_view.actuator_calib_retry) {
					app_view.actuator_calib_retry = false;
					ActuatorCalib_retry();
				} else {
					ActuatorCalib_exit();
					if (state == ACTUATOR_CALIB_READY) {
						ActuatorCalib_getCalib(&app_actuator_calib);
					} else {
						app_actuator_calib = (ActuatorCalib_Calib){0};
					}
					persistent_dirty = true;
					app_view.menu_mode = APP_MENU_LIST;
				}
			}
			return;
		}

		if (state == ACTUATOR_CALIB_CENTERING) {
			// Level 0: Move SX / Move DX buttons, level 1: step duration slider, level 2: confirm
			if (event.type == BUTTON_SHORT_PRESS) {
				if (event.buttonID == BUTTON_UP) {
					app_view.actuator_calib_level = (app_view.actuator_calib_level + 2) % 3;
					return;
				}
				if (event.buttonID == BUTTON_DOWN) {
					app_view.actuator_calib_level = (app_view.actuator_calib_level + 1) % 3;
					return;
				}
				if (app_view.actuator_calib_level == 0) {
					if (event.buttonID == BUTTON_LEFT) {
						app_view.actuator_calib_step_right = false;
						return;
					}
					if (event.buttonID == BUTTON_RIGHT) {
						app_view.actuator_calib_step_right = true;
						return;
					}
				} else if (app_view.actuator_calib_level == 1) {
					int32_t step_ms = app_view.actuator_calib_step_ms;
					if (event.buttonID == BUTTON_LEFT) {
						step_ms -= app_settings.calib_step_increment_ms;
					} else if (event.buttonID == BUTTON_RIGHT) {
						step_ms += app_settings.calib_step_increment_ms;
					} else {
						return;
					}
					if (step_ms < APP_CALIB_STEP_START_MIN) {
						step_ms = APP_CALIB_STEP_START_MIN;
					}
					if (step_ms > APP_CALIB_STEP_START_MAX) {
						step_ms = APP_CALIB_STEP_START_MAX;
					}
					if ((uint16_t)step_ms != app_view.actuator_calib_step_ms) {
						app_view.actuator_calib_step_ms = (uint16_t)step_ms;
						app_settings.calib_step_start_ms = step_ms;
						persistent_dirty = true;
					}
					return;
				} else if (app_view.actuator_calib_level == 2) {
					if (event.buttonID == BUTTON_OK) {
						ActuatorCalib_confirmZero();
					}
					return;
				}
			}
			if (	event.type == BUTTON_PRESS			&&
					event.buttonID == BUTTON_OK		&&
					app_view.actuator_calib_level == 0) {
				App_ActuatorCalibStep();
				return;
			}
			if (	event.type == BUTTON_LONG_PRESS		&&
					event.buttonID == BUTTON_OK		&&
					app_view.actuator_calib_level == 0) {
				App_ActuatorCalibRepeatStart();
				return;
			}
		}
		return;
	}

	if (app_view.menu_mode == APP_MENU_STEERING_CALIB) {
		if (event.type != BUTTON_SHORT_PRESS) {
			return;
		}

		const SteeringSensor_CalibState state = SteeringSensor_getCalibState();
		if (	state == STEERING_SENSOR_CALIB_READY	||
				state == STEERING_SENSOR_CALIB_FAILED) {
			if (state == STEERING_SENSOR_CALIB_FAILED) {
				if (event.buttonID == BUTTON_LEFT) {
					app_view.steering_calib_retry = false;
				} else if (event.buttonID == BUTTON_RIGHT) {
					app_view.steering_calib_retry = true;
				}
			}
			if (event.buttonID == BUTTON_OK) {
				if (	state == STEERING_SENSOR_CALIB_FAILED	&&
						app_view.steering_calib_retry) {
					app_view.steering_calib_retry = false;
					SteeringSensor_startCalib();
				} else {
					SteeringSensor_leaveResult();
					if (	state == STEERING_SENSOR_CALIB_FAILED	&&
							app_calib.isValid) {
						SteeringSensor_startReading();
					}
					app_view.menu_mode = APP_MENU_LIST;
				}
			}
			return;
		}

		if (	event.buttonID == BUTTON_OK					&&
				(state == STEERING_SENSOR_WAIT_ZERO		||
				 state == STEERING_SENSOR_WAIT_LEFT_STOP	||
				 state == STEERING_SENSOR_SWEEP)) {
			SteeringSensor_confirmStep();
		}
		return;
	}

	// On the Settings landing page, OK button (short press) opens the menu, IF the menu was not already open
	// Any other button is used as usual to navigate between pages
	if (app_view.menu_mode == APP_MENU_CLOSED) {
		if ((event.buttonID == BUTTON_OK) && (event.type == BUTTON_SHORT_PRESS)) {
			app_view.menu = &menu_setting_topLevel;	// Select the Top Level menu as the one showed first
			app_view.selected_item = 0;				// Define the index of the item selected in the current menu
			app_view.menu_mode = APP_MENU_LIST;		// The menu, at its startup, must be navigable at its top level
		} else {
			// If the Menu is not open, other buttons are used as usual to navigate between pages
			App_HandleNavigationButton(event);
		}
		return;
	}
	
	// If the Menu Navigation is open, an OK long press returns Home
	const App_Menu*		menu = app_view.menu;
	const App_MenuItem*	item = &menu->items[app_view.selected_item];
	if ((event.buttonID == BUTTON_OK) && (event.type == BUTTON_LONG_PRESS)) {
		app_view.page = APP_PAGE_HOME;
		return;
	}

	// While editing, a debounced press applies the step immediately
	if (	(app_view.menu_mode == APP_MENU_EDIT)		&&	// Step on press applies to edit mode only
			(event.type == BUTTON_PRESS)) {				// Debounced press down
		if ((event.buttonID == BUTTON_LEFT) || (event.buttonID == BUTTON_RIGHT)) {
			if (!App_EditStep(item->parameter, event.buttonID)) {
				music_play(MUSIC_SOUND_DENY, APP_SOUND_PRIORITY_UI, false, 0);
			}
			return;
		}
	}

	// While editing, holding LEFT or RIGHT starts the automatic repetition
	if (	(app_view.menu_mode == APP_MENU_EDIT)		&&	// Repetition applies to the edit mode only
			(event.type == BUTTON_LONG_PRESS)) {			// The long press starts it
		if ((event.buttonID == BUTTON_LEFT) || (event.buttonID == BUTTON_RIGHT)) {
			App_EditRepeatStart(event.buttonID);
			return;
		}
	}

	// Only short presses of buttons are used to navigate menu!
	if (event.type != BUTTON_SHORT_PRESS) {
		return;
	}

	// Decide how to handle button inputs based on the Menu mode the App is in at the moment
	switch (app_view.menu_mode) {

		case APP_MENU_LIST:
			// Button Down moves the menu selection to next item (at last element it does nothing)
			if (event.buttonID == BUTTON_DOWN) {
				if (app_view.selected_item + 1 < menu->item_count) {
					app_view.selected_item++;
				} else {
					music_play(MUSIC_SOUND_DENY, APP_SOUND_PRIORITY_UI, false, 0);
				}
			// Button Up moves the menu selection to previous item (at first element it does nothing)
			} else if (event.buttonID == BUTTON_UP) {
				if (app_view.selected_item != 0) {
					app_view.selected_item--;
				} else {
					music_play(MUSIC_SOUND_DENY, APP_SOUND_PRIORITY_UI, false, 0);
				}
			// OK and RIGHT buttons enter in the selected item, LEFT moves back
			} else if ((event.buttonID == BUTTON_OK) || (event.buttonID == BUTTON_RIGHT)) {
				App_MenuEnter(item);
			} else if (event.buttonID == BUTTON_LEFT) {
				// Move to the previous Menu level!
				App_MenuBack();
			}
			break;

		case APP_MENU_EDIT: {
			// OK confirms the selected parameter value and exits to the previous menu
			if (event.buttonID == BUTTON_OK) {
				*item->parameter->value = app_view.edit_value;	// Saves the selected value in the App
				persistent_dirty = true;						// Save the updated settings persistently
				app_view.menu_mode = APP_MENU_LIST;				// Show the previous menu again
			}
			break;
		}

		case APP_MENU_CONFIRM:
			if ((event.buttonID == BUTTON_UP) || (event.buttonID == BUTTON_DOWN)) {
				app_view.confirm_ok = !app_view.confirm_ok;
			// Button OK press indicates the confirmation of the selectd action (OK or CANCEL)
			} else if (event.buttonID == BUTTON_OK) {
				if (app_view.confirm_ok) {
					item->action();						// If action is confirmed, launch the function!
				} else {
					app_view.menu_mode = APP_MENU_LIST;	// If the action is cacelled, show the menu again
				}
			// RIGHT always runs the action, LEFT always cancels
			} else if (event.buttonID == BUTTON_RIGHT) {
				item->action();
			} else if (event.buttonID == BUTTON_LEFT) {
				app_view.menu_mode = APP_MENU_LIST;
			}
			break;

		default:
			Error_Handler();
			break;
	}
}




// CAN page keeps the navigation, so only the long OK is handled here
static void App_HandleCanButton(button_event_t event) {
	if (event.buttonID == BUTTON_OK && event.type == BUTTON_LONG_PRESS) {
		app_view.page = APP_PAGE_HOME;
		return;
	}

	// Left and right always change page, as on every other page
	if (event.buttonID == BUTTON_LEFT || event.buttonID == BUTTON_RIGHT) {
		App_HandleNavigationButton(event);
		return;
	}

	if (event.type == BUTTON_SHORT_PRESS) {
		UI_Can_HandleKey(&app_view, event);
	}
}

// Read the latest road feedback from the CAN bus and keep the App state in sync
static void App_CAN_updateRoadFeedback(void)
{
	CAN_Message message;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_ROAD_FEEDBACK, &message)			&&	// A new frame arrived
			CAN_Protocol_DecodeRoadFeedback(&message.frame, &can_road_feedback)) {	// Frame matches the message
		app_view.road.received_at_ms = message.last_ms;
		app_view.road.actual_angle_deci_deg = can_road_feedback.actual_angle_deci_deg;
		app_view.road.actuator_fault = can_road_feedback.actuator_fault;
		app_view.road.interlock_ok = can_road_feedback.interlock_ok;
		app_view.road.speed_valid = can_road_feedback.speed_valid;
		app_view.road.need_calib = can_road_feedback.need_calib;
		app_view.road.position_valid = can_road_feedback.position_valid;
		app_view.road.need_settings = can_road_feedback.need_settings;
		app_view.road.motor_supply_low = can_road_feedback.motor_supply_low;
		app_view.road.motor_voltage_decivolt = can_road_feedback.motor_voltage_decivolt;
		app_view.road.valid = true;
		app_view.operating.vehicle_speed_kmh = can_road_feedback.vehicle_speed_kmh;
	}
	app_view.road.stale = (uint32_t)(HAL_GetTick() - app_view.road.received_at_ms) >
			APP_CAN_ROAD_STALE_MS;
}

static void App_ActuatorCalibUpdate(void) {
	ActuatorCalib_RoadStatus status;
	status.valid = app_view.road.valid;
	status.need_calib = app_view.road.need_calib;
	status.actuator_fault = app_view.road.actuator_fault;
	status.interlock_ok = app_view.road.interlock_ok;
	status.position_valid = app_view.road.position_valid;
	ActuatorCalib_updateRoadStatus(&status);
	ActuatorCalib_process();
}

static bool App_SensorUsable(void) {
	const Sensor_State* sensor = &app_view.sensor;
	return	(sensor->received_at_ms != 0)	&&	// At least one sample received
			sensor->valid					&&	// Sample valid
			!sensor->stale					&&	// Sample fresh
			(sensor->channel_a_valid || sensor->channel_b_valid)	&&	// At least one channel valid
			!sensor->plausibility_fault;		// Plausibility check passed
}

static bool App_SpeedUsable(void) {
	return	app_view.road.valid		&&	// A feedback has been received
			app_view.road.speed_valid;		// Speed reading valid
}

static int32_t App_SteeringTimeConstant(App_DriveMode mode) {
	switch (mode) {
		case APP_DRIVE_ECO:
			return app_settings.steering_eco_tau_ms;
		case APP_DRIVE_NORMAL:
			return app_settings.steering_normal_tau_ms;
		case APP_DRIVE_SPORT:
			return app_settings.steering_sport_tau_ms;
		default:
			Error_Handler();
			return 0;
	}
}

static void App_UpdateSteeringValidity(bool sensor_usable, bool speed_usable) {
	const App_DriveMode mode = app_view.operating.drive_mode;
	steering_request_valid =	(mode != APP_DRIVE_PARK)	&&	// Steering enabled
								sensor_usable		&&	// Sensor angle usable
								speed_usable;			// Speed usable for the target
}

static void App_SteeringUpdate(void) {
	const uint32_t now = HAL_GetTick();
	const App_DriveMode mode = app_view.operating.drive_mode;
	if (	steering_last_mode == APP_DRIVE_PARK	&&	// Leaving PARK
			mode != APP_DRIVE_PARK) {					// Entering a driving mode
		SteeringResponse_restart();
	}
	steering_last_mode = mode;

	const bool sensor_usable = App_SensorUsable();
	const bool speed_usable = App_SpeedUsable();
	App_UpdateSteeringValidity(sensor_usable, speed_usable);

	uint32_t elapsed_ms = now - steering_last_update_ms;
	steering_last_update_ms = now;
	if (	sensor_usable						&&	// Sensor angle usable
			speed_usable					&&	// Speed usable for the target
			mode != APP_DRIVE_PARK) {				// Steering enabled
		if (steering_update_paused) {
			elapsed_ms = 0;
			steering_update_paused = false;
		}
		SteeringResponse_update(app_view.operating.steering_angle_deci_deg,
				app_view.operating.vehicle_speed_kmh,
				app_settings.steering_max_wheel_deci_deg,
				app_settings.steering_max_road_deci_deg,
				App_SteeringTimeConstant(mode), elapsed_ms);
	} else {
		steering_update_paused = true;
	}
}

static void App_CAN_SendSteeringRequest(void) {
	const uint32_t now = HAL_GetTick();
	if ((uint32_t)(now - steering_request_tx_ms) < APP_CAN_STEERING_PERIOD_MS) {
		return;
	}
	steering_request_tx_ms = now;

	const SteeringResponse_Output* output = SteeringResponse_getOutput();
	CAN_Protocol_SteeringRequestData request;
	request.target_angle_deci_deg = output->target_angle_deci_deg;
	request.request_valid = steering_request_valid;
	CAN_Frame frame;
	CAN_Protocol_EncodeSteeringRequest(&request, &frame);
	(void)CAN_Send(&frame);
}

static bool App_CAN_SettingsChanged(void) {
	return	!settings_sent.valid							||
			settings_sent.motor_p != app_settings.motor_p ||
			settings_sent.motor_i != app_settings.motor_i ||
			settings_sent.motor_d != app_settings.motor_d ||
			settings_sent.motor_window != app_settings.motor_window ||
			settings_sent.motor_current_limit_mA != app_settings.motor_current_limit_mA ||
			settings_sent.motor_supply_min_deci_volt != app_settings.motor_supply_min_deci_volt ||
			settings_sent.max_road_deci_deg != app_settings.steering_max_road_deci_deg ||
			settings_sent.step_duration_ms != app_view.actuator_calib_step_ms;
}

static void App_CAN_SendSettings(void) {
	CAN_Frame frame;

	CAN_Protocol_HumanSettingsData settings;
	settings.p = (uint16_t)app_settings.motor_p;
	settings.i = (uint16_t)app_settings.motor_i;
	settings.d = (uint8_t)app_settings.motor_d;
	settings.window = (uint8_t)app_settings.motor_window;
	settings.current_limit_mA = (uint16_t)app_settings.motor_current_limit_mA;
	settings.supply_min_decivolt = (uint8_t)app_settings.motor_supply_min_deci_volt;
	CAN_Protocol_EncodeHumanSettings(&settings, &frame);
	(void)CAN_Send(&frame);

	CAN_Protocol_HumanCalibSettingsData calib;
	calib.max_road_deci_deg = (uint16_t)app_settings.steering_max_road_deci_deg;
	calib.step_duration_ms = app_view.actuator_calib_step_ms;
	CAN_Protocol_EncodeHumanCalibSettings(&calib, &frame);
	(void)CAN_Send(&frame);

	settings_sent.valid = true;
	settings_sent.motor_p = app_settings.motor_p;
	settings_sent.motor_i = app_settings.motor_i;
	settings_sent.motor_d = app_settings.motor_d;
	settings_sent.motor_window = app_settings.motor_window;
	settings_sent.motor_current_limit_mA = app_settings.motor_current_limit_mA;
	settings_sent.motor_supply_min_deci_volt = app_settings.motor_supply_min_deci_volt;
	settings_sent.max_road_deci_deg = app_settings.steering_max_road_deci_deg;
	settings_sent.step_duration_ms = app_view.actuator_calib_step_ms;
	settings_tx_ms = HAL_GetTick();
}

static void App_CAN_SettingsProcess(void) {
	if (App_CAN_SettingsChanged()) {
		App_CAN_SendSettings();
		return;
	}
	if (	app_view.road.valid			&&
			app_view.road.need_settings	&&
			(uint32_t)(HAL_GetTick() - settings_tx_ms) >= APP_CAN_SETTINGS_PERIOD_MS) {
		App_CAN_SendSettings();
	}
}

static void App_SupplyUpdate(void) {
	const uint32_t now = HAL_GetTick();
	if ((int32_t)(now - supply_next_ms) < 0) {
		return;
	}
	supply_next_ms = now + APP_SUPPLY_PERIOD_MS;

	ADC_Sample reference;
	if (!ADC_readOnce(&supply_reference_signal, &reference)) {
		app_view.supply.valid = false;
		return;
	}
	ADC_Sample sample;
	if (!ADC_readOnce(&supply_signal, &sample)) {
		app_view.supply.valid = false;
		return;
	}

	// Convert the ADC pin voltage back to the input supply in tenths of a volt
	const uint32_t scaled_mV = sample.voltage_mV * APP_SUPPLY_RATIO_NUMERATOR;
	app_view.supply.voltage_deci_volt = (uint16_t)(
			(scaled_mV + APP_SUPPLY_RATIO_DENOMINATOR / 2) / APP_SUPPLY_RATIO_DENOMINATOR);
	app_view.supply.valid = true;
}

static void App_SensorUpdate(void) {
	const SteeringSensor_Sample* sample = SteeringSensor_getSample();
	Sensor_State* sensor = &app_view.sensor;

	sensor->valid = sample->valid;
	sensor->channel_a_angle_deci_deg = sample->channel_a_angle_deci_deg;
	sensor->channel_b_angle_deci_deg = sample->channel_b_angle_deci_deg;
	sensor->channel_a_valid = sample->channel_a_valid;
	sensor->channel_b_valid = sample->channel_b_valid;
	sensor->plausibility_fault = sample->plausibility_fault;
	sensor->deviation_limit_deci_deg = sample->deviation_limit_deci_deg;
	sensor->received_at_ms = sample->received_at_ms;
	if (sample->received_at_ms == 0) {
		sensor->stale = true;
	} else {
		sensor->stale = (uint32_t)(HAL_GetTick() - sample->received_at_ms) >
				STEERING_SENSOR_STALE_MS;
	}

	if (!sample->valid) {
		return;
	}

	if (sample->state == STEERING_SENSOR_SAMPLE_OK) {
		const int32_t average = ((int32_t)sample->channel_a_angle_deci_deg +
				(int32_t)sample->channel_b_angle_deci_deg) / 2;
		app_view.operating.steering_angle_deci_deg = (int16_t)average;
	} else if (sample->state == STEERING_SENSOR_SAMPLE_CHANNEL_A_INVALID) {
		app_view.operating.steering_angle_deci_deg = sample->channel_b_angle_deci_deg;
	} else if (sample->state == STEERING_SENSOR_SAMPLE_CHANNEL_B_INVALID) {
		app_view.operating.steering_angle_deci_deg = sample->channel_a_angle_deci_deg;
	}
}

static void App_ProcessStatus(void) {
	uint16_t faults = 0;
	const Sensor_State* sensor = &app_view.sensor;

	// Judge the sensor once a sample has been produced
	if (sensor->received_at_ms != 0) {
		if (sensor->valid) {
			if (!sensor->channel_a_valid && !sensor->channel_b_valid) {
				faults |= APP_FAULT_BOTH;
			} else if (!sensor->channel_a_valid) {
				faults |= APP_FAULT_CHANNEL_A;
			} else if (!sensor->channel_b_valid) {
				faults |= APP_FAULT_CHANNEL_B;
			}
			if (sensor->plausibility_fault) {
				faults |= APP_FAULT_PLAUSIBILITY;
			}
		}
		if (sensor->stale) {
			faults |= APP_FAULT_SENSOR_STALE;
		}
	}

	// Connection comes from the feedback stale timeout only
	if (app_view.road.stale) {
		faults |= APP_FAULT_ROAD;
	}
	if (app_view.road.valid) {
		if (app_view.menu_mode != APP_MENU_ACTUATOR_CALIB) {
			if (	app_view.road.actuator_fault	||	// Road Side cannot follow the request
					!app_view.road.position_valid) {	// Position reading not plausible
				faults |= APP_FAULT_ACTUATOR;
			}
			if (!app_view.road.interlock_ok) {	// Interlock open
				faults |= APP_FAULT_INTERLOCK;
			}
			if (app_view.road.motor_supply_low) {	// Motor supply below threshold
				faults |= APP_FAULT_MOTOR_SUPPLY;
			}
		}
		if (!app_view.road.speed_valid) {
			faults |= APP_FAULT_SPEED;
		}
	}

	// Check the error threshold before the warning one
	if (app_view.supply.valid) {
		if (app_view.supply.voltage_deci_volt < app_settings.supply_error_deci_volt) {
			faults |= APP_FAULT_SUPPLY_ERROR;
		} else if (app_view.supply.voltage_deci_volt < app_settings.supply_warning_deci_volt) {
			faults |= APP_FAULT_SUPPLY_WARNING;
		}
		if (app_view.supply.voltage_deci_volt > app_settings.supply_over_deci_volt) {
			faults |= APP_FAULT_SUPPLY_OVER;
		}
	}

	const uint16_t new_faults = faults & ~active_faults;
	if (new_faults != 0U) {
		bool new_error = false;
		bool new_warning = false;
		for (size_t i = 0; i < sizeof(fault_banners) / sizeof(fault_banners[0]); i++) {
			if ((new_faults & fault_banners[i].fault) == 0U) {
				continue;
			}
			if (fault_banners[i].severity == BANNER_ERROR) {
				new_error = true;
				Banner_Show(BANNER_ERROR, "STOP THE VEHICLE IMMEDIATELY",
						fault_banners[i].text);
			} else {
				new_warning = true;
				Banner_Show(BANNER_WARNING, "STOP FOR SERVICE SOON",
						fault_banners[i].text);
			}
		}
		if (new_error) {
			music_play(MUSIC_SOUND_ERROR, APP_SOUND_PRIORITY_CRITICAL, false, 0);
		} else if (new_warning) {
			music_play(MUSIC_SOUND_WARNING, APP_SOUND_PRIORITY_WARNING, false, 0);
		}
	}
	active_faults = faults;
	app_view.faults = faults;
}

static bool App_HasErrorFault(void) {
	for (size_t i = 0; i < sizeof(fault_banners) / sizeof(fault_banners[0]); i++) {
		if (	fault_banners[i].severity == BANNER_ERROR		&&
				(app_view.faults & fault_banners[i].fault) != 0U) {
			return true;
		}
	}
	return false;
}

static bool App_HasWarningFault(void) {
	for (size_t i = 0; i < sizeof(fault_banners) / sizeof(fault_banners[0]); i++) {
		if (	fault_banners[i].severity == BANNER_WARNING	&&
				(app_view.faults & fault_banners[i].fault) != 0U) {
			return true;
		}
	}
	return false;
}

static bool App_DriveReady(void) {
	return	app_calib.isValid	&&	// Steering wheel calibrated
			!app_view.road.need_calib	&&	// Road Side calibrated
			!app_view.road.need_settings	&&	// Road Side settings received
			!App_HasErrorFault();			// No active error
}

static void App_ApplyUISettings(void) {
	LED_HumanSide_setBrightness((uint8_t)app_settings.led_brightness);
	music_setVolume((uint16_t)app_settings.speaker_volume * 10);
}

static uint8_t App_SpeedPercent(void) {
	uint32_t speed = app_view.operating.vehicle_speed_kmh;
	if (speed >= STEERING_RESPONSE_SPEED_MAX_KMH) {
		return 100;
	}
	return (uint8_t)(speed * 100 / STEERING_RESPONSE_SPEED_MAX_KMH);
}

static void App_LEDUpdate(void) {
	const bool error = App_HasErrorFault();
	const bool ready = App_DriveReady();

	if (error) {
		LED_HumanSide_setStrip(LED_HUMAN_STRIP_FAULT, 0);
	} else if (	app_view.menu_mode == APP_MENU_STEERING_CALIB	||	// Steering wheel calibration
				app_view.menu_mode == APP_MENU_ACTUATOR_CALIB) {	// Road Side calibration
		LED_HumanSide_setStrip(LED_HUMAN_STRIP_F1, 0);
	} else if (app_view.operating.drive_mode == APP_DRIVE_PARK) {
		LED_HumanSide_setStrip(LED_HUMAN_STRIP_WAVE, 0);
	} else {
		LED_HumanSide_setStrip(LED_HUMAN_STRIP_FILL, App_SpeedPercent());
	}

	LED_HumanSide_setLed(LED_HUMAN_ALIVE, LED_HUMAN_LED_BLINK, APP_LED_ALIVE_PERIOD_MS);
	if (error) {
		LED_HumanSide_setLed(LED_HUMAN_FAULT, LED_HUMAN_LED_ON, 0);
	} else {
		LED_HumanSide_setLed(LED_HUMAN_FAULT, LED_HUMAN_LED_OFF, 0);
	}
	if (ready) {
		LED_HumanSide_setLed(LED_HUMAN_READY, LED_HUMAN_LED_ON, 0);
	} else {
		LED_HumanSide_setLed(LED_HUMAN_READY, LED_HUMAN_LED_OFF, 0);
	}
	if (App_HasWarningFault()) {
		LED_HumanSide_setLed(LED_HUMAN_ACTIVITY, LED_HUMAN_LED_ON, 0);
	} else {
		LED_HumanSide_setLed(LED_HUMAN_ACTIVITY, LED_HUMAN_LED_OFF, 0);
	}
}

#if APP_BANNER_DEMO
static const char* const demo_alerts[][2] = {
	{"DEMO BANNER", "Short secondary example"},
	{"SECOND BANNER", "This secondary text is long enough to wrap on two lines inside the box"},
	{"THIRD BANNER", NULL},
	{"LONG PRIMARY TITLE THAT WRAPS BY ITSELF", NULL}
};

static uint32_t demo_next_ms = APP_BANNER_DEMO_MS;
static uint8_t demo_index;

static void App_BannerDemo(void) {
	uint32_t now = HAL_GetTick();
	if ((int32_t)(now - demo_next_ms) < 0) {
		return;
	}
	demo_next_ms = now + APP_BANNER_DEMO_MS;

	const char* primary = demo_alerts[demo_index][0];
	const char* secondary = demo_alerts[demo_index][1];
	demo_index = (demo_index + 1) % (sizeof(demo_alerts) / sizeof(demo_alerts[0]));
	Banner_Show(BANNER_ERROR, primary, secondary);
}
#endif

// Build the snapshot from the current settings and active calibration
static void App_PersistCompose(void) {
	persistent_snapshot.version = APP_PERSISTENT_VERSION;
	persistent_snapshot.settings = app_settings;
	persistent_snapshot.steering_calib = app_calib;
	persistent_snapshot.steer_actuator_calib = app_actuator_calib;
}

// Load the persistent record before the main loop starts
static void App_PersistLoad(void) {
	bool ready = false;
	bool found = false;
	while (!FlashRingManager_load(&persistent_snapshot, &ready, &found)) {
		FlashRingManager_process();
	}
	if (!found) {
		return;
	}
	while (!ready) {
		FlashRingManager_process();
	}
	if (persistent_snapshot.version != APP_PERSISTENT_VERSION) {
		return;
	}

	app_settings = persistent_snapshot.settings;
	if (persistent_snapshot.steering_calib.isValid) {
		SteeringSensor_setCalib(&persistent_snapshot.steering_calib);
		app_calib = persistent_snapshot.steering_calib;
		SteeringSensor_startReading();
	}
	if (persistent_snapshot.steer_actuator_calib.isValid) {
		ActuatorCalib_setCalib(&persistent_snapshot.steer_actuator_calib);
		app_actuator_calib = persistent_snapshot.steer_actuator_calib;
	}
}

// Save the snapshot when something changed and the ring is free
static void App_PersistProcess(void) {
	if (persistent_ready) {
		persistent_ready = false;
	}

	if (!persistent_dirty) {
		return;
	}
	App_PersistCompose();
	if (FlashRingManager_save(&persistent_snapshot, &persistent_ready)) {
		persistent_dirty = false;
	}
}

// =======================================================================
// Public API
// =======================================================================

void App_Init(void) {
	// Put all the data in the main App State data structure at 0
	app_view = (App_View){0};
	active_faults = 0;
	app_calib = (SteeringSensor_Calib){0};
	last_calib_state = STEERING_SENSOR_IDLE;
	app_actuator_calib = (ActuatorCalib_Calib){0};

	// Put settings at their defaults before loading the persistent record
	app_settings.UI_refresh_period_ms			= APP_REFRESH_DEFAULT_MS;
	app_settings.developer_mode					= APP_DEVELOPER_MODE_DEFAULT;
	app_settings.led_brightness					= APP_LED_BRIGHTNESS_DEFAULT;
	app_settings.speaker_volume					= APP_SPEAKER_VOLUME_DEFAULT;
	app_settings.startup_effects				= APP_STARTUP_EFFECTS_DEFAULT;
	app_settings.steering_max_wheel_deci_deg	= STEERING_RESPONSE_MAX_WHEEL_DEFAULT_DECI_DEG;
	app_settings.steering_max_road_deci_deg		= STEERING_RESPONSE_MAX_ROAD_DEFAULT_DECI_DEG;
	app_settings.steering_eco_tau_ms			= STEERING_RESPONSE_TAU_ECO_DEFAULT_MS;
	app_settings.steering_normal_tau_ms			= STEERING_RESPONSE_TAU_NORMAL_DEFAULT_MS;
	app_settings.steering_sport_tau_ms			= STEERING_RESPONSE_TAU_SPORT_DEFAULT_MS;
	app_settings.supply_warning_deci_volt		= APP_SUPPLY_WARNING_DEFAULT_DECI_VOLT;
	app_settings.supply_error_deci_volt			= APP_SUPPLY_ERROR_DEFAULT_DECI_VOLT;
	app_settings.supply_over_deci_volt			= APP_SUPPLY_OVER_DEFAULT_DECI_VOLT;
	app_settings.motor_p						= APP_MOTOR_P_DEFAULT;
	app_settings.motor_i						= APP_MOTOR_I_DEFAULT;
	app_settings.motor_d						= APP_MOTOR_D_DEFAULT;
	app_settings.motor_window					= APP_MOTOR_WINDOW_DEFAULT;
	app_settings.motor_current_limit_mA			= APP_MOTOR_CURRENT_DEFAULT;
	app_settings.motor_supply_min_deci_volt		= APP_MOTOR_SUPPLY_MIN_DEFAULT;
	app_settings.calib_step_start_ms			= APP_CALIB_STEP_START_DEFAULT;
	app_settings.calib_step_increment_ms		= APP_CALIB_STEP_INCREMENT_DEFAULT;
	app_view.settings							= &app_settings;
	persistent_dirty							= false;
	persistent_ready							= false;

	// Explicity set all the fields that must not be zero at startup
	app_view.sensor.stale			= true;
	app_view.road.stale				= true;
	app_view.road.need_settings		= true;
	app_view.actuator_calib_step_ms	= app_settings.calib_step_start_ms;
	app_view.operating.drive_mode	= APP_DRIVE_PARK;
	app_view.page					= APP_PAGE_HOME;
	app_view.menu					= &menu_setting_topLevel;
	app_view.menu_mode				= APP_MENU_CLOSED;
	app_view.can_selected			= 0;
	app_view.can_open_id			= -1;
	app_view.can_status_open		= false;
	steering_request_valid			= false;
	steering_last_mode				= APP_DRIVE_PARK;
	steering_last_update_ms			= HAL_GetTick();
	steering_update_paused			= false;
	steering_request_tx_ms			= HAL_GetTick();
	supply_next_ms					= HAL_GetTick();
	settings_sent					= (Settings_Sent){0};
	settings_tx_ms					= HAL_GetTick();

	// Initialize all modules directly controlled by the App!
	SteeringResponse_init();
	const SteeringResponse_Output* output = SteeringResponse_getOutput();
	app_view.operating.road_requested_angle_deci_deg = &output->target_angle_deci_deg;
	app_view.operating.steering_ratio_deci = &output->steering_ratio_deci;
	SteeringSensor_init();
	ActuatorCalib_init();
	BUTTON_init();

	// Set up the persistent ring and load it before the main loop starts
	FlashRingManager_setup(FlashAssetManager_assetsEnd(), sizeof(App_Persistent),
			FLASH_MANAGER_RING_ALL_BLOCKS);
	App_PersistLoad();

	// Settings are sent right after the persistent record is loaded
	app_view.actuator_calib_step_ms = (uint16_t)app_settings.calib_step_start_ms;
	App_CAN_SendSettings();

	App_ApplyUISettings();

	// Start the startup animations of sound and LEDs, the display starts on the first UI pass
	if (app_settings.startup_effects) {
		LED_HumanSide_startup();
		music_play(MUSIC_SOUND_STARTUP, APP_SOUND_PRIORITY_STARTUP, false, 0);
	} else {
		UI_SkipStartup();
	}
}

void App_Process(void) {	
	CAN_Process();
	SteeringSensor_process();

	const SteeringSensor_CalibState calib_state = SteeringSensor_getCalibState();
	if (	calib_state == STEERING_SENSOR_CALIB_READY	&&
			last_calib_state != STEERING_SENSOR_CALIB_READY) {
		SteeringSensor_getCalib(&app_calib);
		SteeringSensor_startReading();
		persistent_dirty = true;
	}
	last_calib_state = calib_state;

	App_SensorUpdate();
	App_SupplyUpdate();
	App_CAN_updateRoadFeedback();
	App_ActuatorCalibUpdate();
	App_ProcessStatus();
	
	// Handle all Button Events
	button_event_t event;
	while (button_getEvent(&event)) {
		// Handle the Mode Button Short Press (always changes the Drive Mode 
		// to the next one)
		if (event.buttonID == BUTTON_MODE) {
			if (event.type == BUTTON_SHORT_PRESS) {
				// PARK can be left only with a long press
				if (app_view.operating.drive_mode != APP_DRIVE_PARK) {
					app_view.operating.drive_mode++;
					if (app_view.operating.drive_mode == APP_DRIVE_COUNT) {
						app_view.operating.drive_mode = APP_DRIVE_NORMAL;
					}
					music_play(MUSIC_SOUND_SETTING_CHANGE, APP_SOUND_PRIORITY_UI, false, 0);
				}
			} else if (event.type == BUTTON_LONG_PRESS) {
				// Long press enters and leaves PARK, leaving requires the drive to be ready
				if (app_view.operating.drive_mode == APP_DRIVE_PARK) {
					if (!App_DriveReady()) {
						music_play(MUSIC_SOUND_DENY, APP_SOUND_PRIORITY_UI, false, 0);
						continue;
					}
					app_view.operating.drive_mode = APP_DRIVE_NORMAL;
					music_play(MUSIC_SOUND_DRIVE, APP_SOUND_PRIORITY_UI, false, 0);
				} else {
					app_view.operating.drive_mode = APP_DRIVE_PARK;
					music_play(MUSIC_SOUND_PARK, APP_SOUND_PRIORITY_UI, false, 0);
				}
			}
			continue;
		}

		// The banner owns the commands while it is visible
		if (Banner_IsVisible()) {
			if (event.type == BUTTON_SHORT_PRESS) {
				switch (event.buttonID) {
					case BUTTON_OK:
						Banner_Dismiss();
						break;
					case BUTTON_LEFT:
						Banner_Previous();
						break;
					case BUTTON_RIGHT:
						Banner_Next();
						break;
					default:
						break;
				}
			}
			continue;
		}

		App_Page previous_page = app_view.page;
		App_MenuMode previous_menu_mode = app_view.menu_mode;
		const App_Menu *previous_menu = app_view.menu;
		uint8_t previous_item = app_view.selected_item;
		int32_t previous_value = app_view.edit_value;
		bool previous_confirm = app_view.confirm_ok;

		if (app_view.page == APP_PAGE_SETTINGS) {
			App_HandleSettingsButton(event);
		} else if (app_view.page == APP_PAGE_CAN) {
			App_HandleCanButton(event);
		} else {
			App_HandleNavigationButton(event);
		}

		if (previous_menu_mode == APP_MENU_EDIT && event.buttonID == BUTTON_OK &&
			event.type == BUTTON_SHORT_PRESS) {
			music_play(MUSIC_SOUND_CONFIRM, APP_SOUND_PRIORITY_UI, false, 0);
		} else if (previous_menu_mode == APP_MENU_EDIT && previous_value != app_view.edit_value) {
			music_play(MUSIC_SOUND_SETTING_CHANGE, APP_SOUND_PRIORITY_UI, false, 0);
		} else if (previous_page != app_view.page || previous_menu != app_view.menu ||
			previous_menu_mode != app_view.menu_mode || previous_item != app_view.selected_item ||
			previous_confirm != app_view.confirm_ok) {
			music_play(MUSIC_SOUND_NAVIGATE, APP_SOUND_PRIORITY_UI, false, 0);
		}
	}

	App_SteeringUpdate();
	App_CAN_SendSteeringRequest();
	App_CAN_SettingsProcess();
	App_EditRepeatProcess();
	App_ActuatorCalibRepeatProcess();
	App_ApplyUISettings();
	App_LEDUpdate();
	App_PersistProcess();

#if APP_BANNER_DEMO
	App_BannerDemo();
#endif
}

void App_GetView(App_View *view) {
	if (view == NULL) {
		Error_Handler();
		return;
	}
	*view = app_view;
	if (view->menu_mode == APP_MENU_STEERING_CALIB) {
		view->steering_calib = SteeringSensor_getCalibState();
		view->steering_calib_failure = SteeringSensor_getFailure();
	}
	if (view->menu_mode == APP_MENU_ACTUATOR_CALIB) {
		view->actuator_calib = ActuatorCalib_getState();
		view->actuator_calib_failure = ActuatorCalib_getFailure();
		view->actuator_calib_position_adc = ActuatorCalib_getPositionAdc();
	}
}
