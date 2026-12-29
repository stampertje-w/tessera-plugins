"""Wasmoment: washer, dryer and the cheapest moment to wash, on a Tessera screen."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import smart_display
from esphome.const import CONF_ID

DEPENDENCIES = ["smart_display"]

wasmoment_ns = cg.esphome_ns.namespace("wasmoment")
Wasmoment = wasmoment_ns.class_("Wasmoment", cg.Component)

CONFIG_SCHEMA = cv.Schema({cv.GenerateID(): cv.declare_id(Wasmoment)}).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await smart_display.register_plugin(var, __file__)
