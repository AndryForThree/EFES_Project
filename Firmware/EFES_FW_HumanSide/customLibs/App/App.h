#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>
#include "SteeringSensor.h"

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

// Road wheel feedback, updated from the CAN bus
typedef struct {
	uint32_t	received_at_ms; 			// Last update reception time
	int16_t		actual_angle_deci_deg;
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
	int16_t			road_requested_angle_deci_deg;
	uint16_t		vehicle_speed_kmh;     /* Integer km/h, 0..999 */
	uint16_t		steering_ratio_deci;   /* Ratio in tenths: 128 means 12.8:1 */
	bool			can_online;
	bool			actuator_ready;
	bool			speed_simulated;
	App_DriveMode	drive_mode;				/* Selected by MODE */
} Operating_State;

// ==============================================================================
// Steer By Wire Application parameter that can be personalizable
// ==============================================================================

// Display Referesh Rate parameter (settable in the UI setting menu)
#define APP_REFRESH_DEFAULT_MS	20
#define APP_REFRESH_MIN_MS		5
#define APP_REFRESH_MAX_MS		1000
#define APP_REFRESH_STEP_MS		5

// Period of the automatic step repetition while UP or DOWN is held in edit mode
#define APP_EDIT_REPEAT_PERIOD_MS	100

#define APP_DEVELOPER_MODE_DEFAULT	1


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
	APP_MENU_STEERING_CALIBRATION
} App_MenuMode;




// Type that generalize a parameter of the "Steer by Wire" App, which can be 
// modified with via the Settings menu in UI
typedef struct {
	int32_t*	value;		// Current value of the Parameter
	int32_t		minimum;	// Max value usable for parameter
	int32_t		maximum;	// Min value usable for parameter
	int32_t		step;		// Step usable to modify the parameter
	const char*	unit;		// Label that defines the unit of measure of the Parameter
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
	int32_t				UI_refresh_period_ms;	// UI refersh rate
	int32_t				developer_mode;			// 0: disabled, 1: active

	// CAN page navigation, kept here so it survives redraws and page changes
	int8_t				can_selected;			// Flattened list row, 0 is the status row
	int32_t				can_open_id;			// Expanded message id, -1 when none
	bool				can_status_open;		// Error counters under the status row

	// Device state exposed to readers
	SteeringSensor_State	steering_calibration;
	Sensor_State		sensor;
	RoadFeedback_State	road;
	Operating_State		operating;

} App_View;



void App_Init		(void);				// General Initialization of the SteerByWire Application
void App_Process	(void);				// Function to call in the main SuperLoop to advance the App tasks
void App_GetView	(App_View *view);


#endif
