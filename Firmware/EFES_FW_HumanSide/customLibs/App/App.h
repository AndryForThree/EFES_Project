#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>
#include "SteeringSensor.h"
#include "ActuatorCalib.h"

// ==============================================================================
// Device state owned by the App
// ==============================================================================

// Steering wheel sensor sample, updated by its driver
typedef struct {
	uint32_t	received_at_ms;				// Sensor sample reception time
	int16_t		channel_a_angle_deci_deg;	// Channel A reading (deci degree)
	int16_t		channel_b_angle_deci_deg;	// Channel B reading (deci degree)
	uint16_t	deviation_limit_deci_deg;
	bool		channel_a_valid;			// Channel A valid flag
	bool		channel_b_valid;			// Channel B valid flag
	bool		plausibility_fault; 		// Plausibility check result
	bool		valid;						// Sample is valid and usable
	bool		stale;						// No fresh sample received
} Sensor_State;

// Input supply voltage, updated by the App
typedef struct {
	uint16_t	voltage_deci_volt;	// Tenths of a volt
	bool		valid;				// Reading available
} Supply_State;

// Road wheel feedback, updated from the CAN bus
typedef struct {
	uint32_t	received_at_ms; 			// Last update reception time
	int16_t		actual_angle_deci_deg;
	bool		actuator_fault;				// Road Side cannot follow the request
	bool		interlock_ok;				// Interlock closed
	bool		speed_valid;				// Vehicle speed reading valid
	bool		need_calib;					// Road Side has no valid calibration
	bool		position_valid;				// Road Side position reading is plausible
	bool		need_settings;				// Road Side has no valid settings yet
	bool		motor_supply_low;			// Motor supply below threshold
	uint16_t	motor_voltage_decivolt;		// Motor supply in tenths of a volt
	bool		valid;
	bool		stale;
} RoadFeedback_State;

// Available driving Modes implemented by the App
typedef enum {
	APP_DRIVE_PARK,
	APP_DRIVE_NORMAL,
	APP_DRIVE_ECO,
	APP_DRIVE_SPORT,
	APP_DRIVE_COUNT
} App_DriveMode;

// Operating state of the vehicle
typedef struct {
	int16_t			steering_angle_deci_deg; /* Tenths of a degree; positive = right */
	
	// Both in the same road-wheel reference; the App provides the target and
	// the actual feedback from the road-side ECU. No steering ratio in the UI
	const int16_t*	road_requested_angle_deci_deg;
	uint16_t		vehicle_speed_kmh;     /* Integer km/h, 0..999 */
	const uint16_t*	steering_ratio_deci;   /* Ratio in tenths: 128 means 12.8:1 */
	bool			speed_simulated;
	App_DriveMode	drive_mode;				/* Selected by MODE */
} Operating_State;

// ==============================================================================
// Steer By Wire Application parameter that can be personalizable
// ==============================================================================

// Supply voltage thresholds in tenths of a volt (settable in the UI setting menu)
#define APP_SUPPLY_WARNING_DEFAULT_DECI_VOLT	100
#define APP_SUPPLY_ERROR_DEFAULT_DECI_VOLT		90
#define APP_SUPPLY_THRESHOLD_MIN_DECI_VOLT		50
#define APP_SUPPLY_THRESHOLD_MAX_DECI_VOLT		150
#define APP_SUPPLY_THRESHOLD_STEP_DECI_VOLT		5

#define APP_SUPPLY_OVER_DEFAULT_DECI_VOLT		160
#define APP_SUPPLY_OVER_MIN_DECI_VOLT			50
#define APP_SUPPLY_OVER_MAX_DECI_VOLT			250
#define APP_SUPPLY_OVER_STEP_DECI_VOLT			5

// Display Referesh Rate parameter (settable in the UI setting menu)
#define APP_REFRESH_DEFAULT_MS	20
#define APP_REFRESH_MIN_MS		5
#define APP_REFRESH_MAX_MS		1000
#define APP_REFRESH_STEP_MS		5

// LED chain brightness in percent (settable in the UI setting menu)
#define APP_LED_BRIGHTNESS_DEFAULT	100
#define APP_LED_BRIGHTNESS_MIN		0
#define APP_LED_BRIGHTNESS_MAX		100
#define APP_LED_BRIGHTNESS_STEP		5

// Speaker volume in percent (settable in the UI setting menu)
#define APP_SPEAKER_VOLUME_DEFAULT	100
#define APP_SPEAKER_VOLUME_MIN		0
#define APP_SPEAKER_VOLUME_MAX		100
#define APP_SPEAKER_VOLUME_STEP		5

// Startup animations enable (settable in the UI setting menu)
#define APP_STARTUP_EFFECTS_DEFAULT	1

// Motor control parameters (settable in the UI setting menu)
#define APP_MOTOR_P_DEFAULT			200
#define APP_MOTOR_P_MIN				0
#define APP_MOTOR_P_MAX				1000
#define APP_MOTOR_P_STEP			1

#define APP_MOTOR_I_DEFAULT			0
#define APP_MOTOR_I_MIN				0
#define APP_MOTOR_I_MAX				10000
#define APP_MOTOR_I_STEP			10

#define APP_MOTOR_D_DEFAULT			4
#define APP_MOTOR_D_MIN				0
#define APP_MOTOR_D_MAX				50
#define APP_MOTOR_D_STEP			1

#define APP_MOTOR_WINDOW_DEFAULT	10
#define APP_MOTOR_WINDOW_MIN		1
#define APP_MOTOR_WINDOW_MAX		100
#define APP_MOTOR_WINDOW_STEP		1

#define APP_MOTOR_CURRENT_DEFAULT	3000
#define APP_MOTOR_CURRENT_MIN		0
#define APP_MOTOR_CURRENT_MAX		3000
#define APP_MOTOR_CURRENT_STEP		3

#define APP_MOTOR_SUPPLY_MIN_DEFAULT	90
#define APP_MOTOR_SUPPLY_MIN_MIN		50
#define APP_MOTOR_SUPPLY_MIN_MAX		150
#define APP_MOTOR_SUPPLY_MIN_STEP		5

// Road Side calibration step duration slider (settable in the UI setting menu)
#define APP_CALIB_STEP_START_DEFAULT	1
#define APP_CALIB_STEP_START_MIN		1
#define APP_CALIB_STEP_START_MAX		50
#define APP_CALIB_STEP_INCREMENT_DEFAULT	1
#define APP_CALIB_STEP_INCREMENT_MIN	1
#define APP_CALIB_STEP_INCREMENT_MAX	10
#define APP_CALIB_STEP_INCREMENT_STEP	1

// Period of the automatic step repetition while LEFT or RIGHT is held in edit mode
#define APP_EDIT_REPEAT_PERIOD_MS	200

// Period of the automatic step repetition while LEFT or RIGHT is held during Road Side calibration
#define APP_ACTUATOR_CALIB_REPEAT_PERIOD_MS	100

#define APP_DEVELOPER_MODE_DEFAULT	1

// Settings that are saved persistently by the App
typedef struct {
	int32_t		UI_refresh_period_ms;			// UI refersh rate
	int32_t		developer_mode;					// 0: disabled, 1: active
	int32_t		led_brightness;					// LED chain brightness percent
	int32_t		speaker_volume;					// Speaker volume percent
	int32_t		startup_effects;				// 0: disabled, 1: active
	int32_t		steering_max_wheel_deci_deg;	// Maximum steering wheel angle
	int32_t		steering_max_road_deci_deg;		// Maximum road wheel angle
	int32_t		steering_eco_tau_ms;			// ECO response time constant
	int32_t		steering_normal_tau_ms;			// NORMAL response time constant
	int32_t		steering_sport_tau_ms;			// SPORT response time constant
	int32_t		supply_warning_deci_volt;		// Supply low warning threshold
	int32_t		supply_error_deci_volt;			// Supply low error threshold
	int32_t		supply_over_deci_volt;			// Supply overvoltage error threshold
	int32_t		motor_p;						// Motor control P gain
	int32_t		motor_i;						// Motor control I gain
	int32_t		motor_d;						// Motor control D gain
	int32_t		motor_window;					// Derivative moving average samples
	int32_t		motor_current_limit_mA;			// DRV8874 current limit in mA
	int32_t		motor_supply_min_deci_volt;		// Motor supply minimum in tenths of a volt
	int32_t		calib_step_start_ms;			// Calibration step duration slider start in ms
	int32_t		calib_step_increment_ms;		// Calibration step duration slider increment in ms
} App_Settings;


// ==============================================================================
// Steer By Wire Application data structures
// ==============================================================================

// Pages avaiable in the Steer by Wire UI
typedef enum {
	APP_PAGE_HOME,
	APP_PAGE_SENSOR,
	APP_PAGE_STEERING,
	APP_PAGE_CAN,
	APP_PAGE_SETTINGS,
	APP_PAGE_COUNT
} App_Page;


// Possible items in the a UI Menu!
typedef enum {
	APP_ITEM_SUBMENU,
	APP_ITEM_PARAMETER,
	APP_ITEM_ACTION
} App_MenuItemType;

// Enum that defines all possibile modes in which the menu can be
// Basically it defines how the User can interact with the menu 
typedef enum {	
	APP_MENU_CLOSED,	// Menu navigation not yet opened
	APP_MENU_LIST,		// Navigate the items of the current menu
	APP_MENU_EDIT,		// Edit a parameter value
	APP_MENU_CONFIRM,	// Choose OK or CANCEL before executing an action
	APP_MENU_MESSAGE,	// Show a message, closed with OK
	APP_MENU_STEERING_CALIB,
	APP_MENU_ACTUATOR_CALIB
} App_MenuMode;

// Faults watched by the App, one bit per condition
typedef enum {
	APP_FAULT_CHANNEL_A = 1U << 0,		// Sensor channel A invalid
	APP_FAULT_CHANNEL_B = 1U << 1,		// Sensor channel B invalid
	APP_FAULT_BOTH = 1U << 2,			// Both sensor channels invalid
	APP_FAULT_PLAUSIBILITY = 1U << 3,	// Sensor plausibility fault
	APP_FAULT_SENSOR_STALE = 1U << 4,	// Sensor sample stale
	APP_FAULT_ROAD = 1U << 5,			// Road feedback stale
	APP_FAULT_ACTUATOR = 1U << 6,		// Road Side actuator fault
	APP_FAULT_INTERLOCK = 1U << 7,		// Interlock open
	APP_FAULT_SPEED = 1U << 8,			// Vehicle speed not valid
	APP_FAULT_SUPPLY_ERROR = 1U << 9,	// Supply voltage below error threshold
	APP_FAULT_SUPPLY_WARNING = 1U << 10,	// Supply voltage below warning threshold
	APP_FAULT_SUPPLY_OVER = 1U << 11,	// Supply voltage above overvoltage threshold
	APP_FAULT_MOTOR_SUPPLY = 1U << 12	// Motor supply below threshold
} App_Fault;




// Type that generalize a parameter of the "Steer by Wire" App, which can be 
// modified with via the Settings menu in UI
typedef struct {
	int32_t*	value;			// Current value of the Parameter
	int32_t		minimum;		// Max value usable for parameter
	int32_t		maximum;		// Min value usable for parameter
	int32_t		step;			// Step usable to modify the parameter
	const char*	unit;			// Label that defines the unit of measure of the Parameter
	uint8_t		decimal_places;	// Number of decimal places shown in the editor
} App_Parameter;

// Type that defines a pointer to a function
typedef void (*App_Action)(void);	
typedef struct App_Menu App_Menu;

typedef struct {
	const char*				label;		// Title of the current Menu Item 
	App_MenuItemType		type;		// Type of the Item (so the item can be handled in different ways)
	const App_Menu*			submenu;	// Pointer to submenu (if this item is a SUBMENU)
	const App_Parameter*	parameter;	// Parameter to edit (if this item is a PARAMETER)
	App_Action				action;		// Action/Function to execute (if this item is a ACTION)
} App_MenuItem;

struct App_Menu {
	const char*			title;			// Title of the current Menu
	const App_Menu*		parent;			// Parent Menu of the current Sub-Menu (used when I need to navigate BACK in menu)
	const App_MenuItem*	items;			// List of items in the menu
	uint8_t				item_count;		// Number of sub items in the menu
};


// App general state data structure
typedef struct {
	// UI State
	App_Page			page;					// Current page of the UI being shown
	const App_Menu*		menu;					// Current menu shown in the UI (if in Settings page)
	App_MenuMode		menu_mode;				// Current menu mode, deciding how User can interact with menu
	uint8_t				selected_item;			// Current menu item selected (basically the row of the menu selected)
	int32_t				edit_value;				// Value under editing in Menu Editing Mode
	bool				confirm_ok;				// OK or CANCEL selector in Menu Selection Mode
	const char*			menu_message;			// Text shown in APP_MENU_MESSAGE
	const App_Settings*	settings;				// Settings owned by the App

	// CAN page navigation, kept here so it survives redraws and page changes
	int8_t				can_selected;			// Flattened list row, 0 is the status row
	int32_t				can_open_id;			// Expanded message id, -1 when none
	bool				can_status_open;		// Error counters under the status row

	// Device state exposed to readers
	SteeringSensor_CalibState	steering_calib;
	SteeringSensor_Failure	steering_calib_failure;
	bool					steering_calib_retry;	// Retry selected on the failed result screen
	ActuatorCalib_State		actuator_calib;
	ActuatorCalib_Failure	actuator_calib_failure;
	bool					actuator_calib_retry;	// Retry selected on the result screen
	uint16_t				actuator_calib_position_adc;
	uint8_t					actuator_calib_level;		// Selected control level: 0 buttons, 1 step slider, 2 confirm
	bool					actuator_calib_step_right;	// Move DX button selected instead of Move SX
	uint16_t				actuator_calib_step_ms;		// Current calibration step duration in ms
	Sensor_State		sensor;
	Supply_State		supply;
	RoadFeedback_State	road;
	Operating_State		operating;
	uint16_t			faults;					// Active faults bitmask

} App_View;



void App_Init		(void);				// General Initialization of the SteerByWire Application
void App_Process	(void);				// Function to call in the main SuperLoop to advance the App tasks
void App_GetView	(App_View *view);


#endif
