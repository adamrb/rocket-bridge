# A dashboard and a few automations

The bridge is an ordinary ESPHome device, so everything it reads and controls
can go on a dashboard or into an automation. The entity IDs below are the
defaults (`friendly_name: "Rocket Espresso"` in `rocket-bridge.yaml`).

## The dashboard in the README

![Espresso dashboard](ha-dashboard.png)

It is a sections view built from stock cards (tile, gauge, history-graph)
plus [mini-graph-card](https://github.com/kalkih/mini-graph-card) for the
warm-up chart. Create a dashboard, open the raw configuration editor and
paste this:

```yaml
views:
  - title: Espresso
    path: espresso
    type: sections
    max_columns: 3
    sections:
      - type: grid
        cards:
          - type: heading
            heading: Machine
            icon: mdi:coffee-maker
          - type: tile
            entity: switch.rocket_espresso_power
            name: Power
            features:
              - type: toggle
            features_position: inline
          - type: tile
            entity: binary_sensor.rocket_espresso_coffee_heater
            name: Heater
            color: red
            grid_options: {columns: 6}
          - type: tile
            entity: binary_sensor.rocket_espresso_brewing
            name: Pump
            icon: mdi:coffee
            color: amber
            grid_options: {columns: 6}
          - type: tile
            entity: sensor.rocket_espresso_shot_time
            name: Last shot
            icon: mdi:timer-outline
            grid_options: {columns: 6}
          - type: tile
            entity: binary_sensor.rocket_espresso_water_tank_empty
            name: Water tank
            icon: mdi:water
            grid_options: {columns: 6}
          - type: heading
            heading: Settings
            heading_style: subtitle
          - type: tile
            entity: number.rocket_espresso_brew_temperature
            name: Brew temperature
            hide_state: true
            features:
              - type: numeric-input
                style: buttons
          - type: tile
            entity: number.rocket_espresso_steam_temperature
            name: Steam temperature
            hide_state: true
            features:
              - type: numeric-input
                style: buttons
          - type: tile
            entity: switch.rocket_espresso_steam_boiler
            name: Steam boiler
            grid_options: {columns: 6}
          - type: tile
            entity: switch.rocket_espresso_eco_mode
            name: Eco mode
            grid_options: {columns: 6}
      - type: grid
        column_span: 2
        cards:
          - type: heading
            heading: Boilers
            icon: mdi:thermometer
          - type: gauge
            entity: sensor.rocket_espresso_coffee_boiler_temperature
            name: Coffee boiler
            min: 60
            max: 230
            needle: true
            segments:
              - {from: 60, color: "#4f8cff"}
              - {from: 195, color: "#3fb950"}
              - {from: 212, color: "#f85149"}
            grid_options: {columns: 12}
          - type: gauge
            entity: sensor.rocket_espresso_steam_boiler_temperature
            name: Steam boiler
            min: 60
            max: 280
            needle: true
            segments:
              - {from: 60, color: "#4f8cff"}
              - {from: 240, color: "#3fb950"}
              - {from: 266, color: "#f85149"}
            grid_options: {columns: 12}
          - type: custom:mini-graph-card
            name: Warm-up
            icon: mdi:fire
            hours_to_show: 0.5
            points_per_hour: 360
            line_width: 3
            height: 190
            decimals: 0
            smoothing: false
            show: {legend: true, labels: false, state: true, fill: fade, points: false}
            entities:
              - entity: sensor.rocket_espresso_coffee_boiler_temperature
                name: Coffee
                color: "#4f8cff"
              - entity: sensor.rocket_espresso_steam_boiler_temperature
                name: Steam
                color: "#f0883e"
            grid_options: {columns: full}
          - type: heading
            heading: Today
            heading_style: subtitle
          - type: history-graph
            hours_to_show: 12
            entities:
              - entity: switch.rocket_espresso_power
                name: Power
              - entity: binary_sensor.rocket_espresso_coffee_heater
                name: Heater
              - entity: binary_sensor.rocket_espresso_brewing
                name: Shots
            grid_options: {columns: full}
```

The gauges and their ranges are in °F here. Home Assistant converts the
bridge's temperatures to your unit system, so change `min`, `max` and the
segments if yours is °C.

## Automations

Warm the machine up before you get out of bed:

```yaml
alias: Espresso warm-up on weekdays
triggers:
  - trigger: time
    at: "06:15:00"
conditions:
  - condition: time
    weekday: [mon, tue, wed, thu, fri]
actions:
  - action: switch.turn_on
    target:
      entity_id: switch.rocket_espresso_power
```

Get a notification when it is ready to pull a shot:

```yaml
alias: Espresso machine is ready
triggers:
  - trigger: numeric_state
    entity_id: sensor.rocket_espresso_coffee_boiler_temperature
    above: 200
    for: "00:10:00"
actions:
  - action: notify.mobile_app_your_phone
    data:
      message: The espresso machine is up to temperature.
```

Put it in standby 20 minutes after the last shot:

```yaml
alias: Espresso off after the last shot
mode: restart
triggers:
  - trigger: state
    entity_id: binary_sensor.rocket_espresso_brewing
    to: "off"
    for: "00:20:00"
conditions:
  - condition: state
    entity_id: switch.rocket_espresso_power
    state: "on"
actions:
  - action: switch.turn_off
    target:
      entity_id: switch.rocket_espresso_power
```

Say so when the water tank runs dry:

```yaml
alias: Espresso water tank empty
triggers:
  - trigger: state
    entity_id: binary_sensor.rocket_espresso_water_tank_empty
    to: "on"
actions:
  - action: notify.mobile_app_your_phone
    data:
      message: The espresso machine's water tank is empty.
```

`sensor.rocket_espresso_shot_time` holds the length of the last shot once
`binary_sensor.rocket_espresso_brewing` goes off, which is enough to log
every shot to a spreadsheet or a notebook with one more automation.
