"""Electric boiler optimizer: shows the boiler and its costs. Home Assistant does the planning and the counting."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select, sensor, smart_display, text_sensor
from esphome.const import CONF_ID

DEPENDENCIES = ["smart_display"]

namespace = cg.esphome_ns.namespace("electric_boiler_optimizer")
Optimizer = namespace.class_("Optimizer", cg.Component)

# In the order of `enum Text` in boiler.h.
TEXT_IDS = ["switch_state", "boost", "vacation", "next_run", "last_run", "legionella", "level", "shower",
            "day_price", "night_price", "day_from", "night_from"]
# In the order of set_statistics().
STATISTICS = ["smart_entity", "unsteered_entity", "fixed_entity", "energy_entity"]

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Optimizer),
        cv.Required("power"): cv.use_id(sensor.Sensor),
        cv.Required("language"): cv.use_id(select.Select),
        **{cv.Required(name): cv.use_id(text_sensor.TextSensor) for name in TEXT_IDS},
        **{cv.Required(name): cv.string for name in STATISTICS},
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_power(await cg.get_variable(config["power"])))
    cg.add(var.set_language(await cg.get_variable(config["language"])))
    for index, name in enumerate(TEXT_IDS):
        cg.add(var.set_text_entity(index, await cg.get_variable(config[name])))
    cg.add(var.set_statistics(*(config[name] for name in STATISTICS)))
    await smart_display.register_plugin(var, __file__)
