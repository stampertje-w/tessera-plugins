"""Wasmoment: washer, dryer and the cheapest moment to wash, on a Tessera screen."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select, smart_display
from esphome.const import CONF_ID

DEPENDENCIES = ["smart_display"]

wasmoment_ns = cg.esphome_ns.namespace("wasmoment")
Wasmoment = wasmoment_ns.class_("Wasmoment", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Wasmoment),
        cv.Required("language"): cv.use_id(select.Select),
        cv.Required("look"): cv.use_id(select.Select),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_language(await cg.get_variable(config["language"])))
    cg.add(var.set_look(await cg.get_variable(config["look"])))
    await smart_display.register_plugin(var, __file__)
