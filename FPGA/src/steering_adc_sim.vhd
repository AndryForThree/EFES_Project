library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Synthetic 10-bit ADC readings for two independent steering sensor dies
entity steering_adc_sim is
    port (
        angle_deg_i : in  integer range -170 to 170;
        cos_a_o     : out unsigned(9 downto 0);
        sin_a_o     : out unsigned(9 downto 0);
        cos_b_o     : out unsigned(9 downto 0);
        sin_b_o     : out unsigned(9 downto 0)
    );
end entity steering_adc_sim;

architecture rtl of steering_adc_sim is
    constant SINE_SCALE : positive := 1024;

    type sine_table_t is array (0 to 90) of natural range 0 to SINE_SCALE;
    -- One entry per degree, scaled by SINE_SCALE
    constant SINE_QUARTER : sine_table_t := (
           0,   18,   36,   54,   71,   89,  107,  125,  143,  160,
         178,  195,  213,  230,  248,  265,  282,  299,  316,  333,
         350,  367,  384,  400,  416,  433,  449,  465,  481,  496,
         512,  527,  543,  558,  573,  587,  602,  616,  630,  644,
         658,  672,  685,  698,  711,  724,  737,  749,  761,  773,
         784,  796,  807,  818,  828,  839,  849,  859,  868,  878,
         887,  896,  904,  912,  920,  928,  935,  943,  949,  956,
         962,  968,  974,  979,  984,  989,  994,  998, 1002, 1005,
        1008, 1011, 1014, 1016, 1018, 1020, 1022, 1023, 1023, 1024,
        1024
    );

    function sine_scaled(angle_deg : integer range -359 to 359) return integer is
        variable phase : natural range 0 to 359;
    begin
        if angle_deg < 0 then
            phase := angle_deg + 360;
        else
            phase := angle_deg;
        end if;

        if phase <= 90 then
            return SINE_QUARTER(phase);
        elsif phase <= 180 then
            return SINE_QUARTER(180 - phase);
        elsif phase <= 270 then
            return -SINE_QUARTER(phase - 180);
        else
            return -SINE_QUARTER(360 - phase);
        end if;
    end function;

    function adc_value(offset : natural; amplitude : natural; angle_deg : integer) return unsigned is
        variable scaled : natural;
    begin
        scaled := offset * SINE_SCALE + amplitude * sine_scaled(angle_deg);
        return to_unsigned((scaled + SINE_SCALE / 2) / SINE_SCALE, 10);
    end function;
begin
    -- Give the two dies distinct offsets, gains and phase errors
    cos_a_o <= adc_value(520, 250, angle_deg_i + 90);
    sin_a_o <= adc_value(490, 200, angle_deg_i + 8);

    -- The second die observes the opposite direction
    cos_b_o <= adc_value(510, 210, 90 - angle_deg_i);
    sin_b_o <= adc_value(500, 240, -angle_deg_i - 11);
end architecture rtl;
