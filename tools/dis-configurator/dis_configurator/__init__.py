"""DIS page configurator -- PC-side tool generating the compile-time page
configuration (dis_generated.h) for the ESP32 'dis' component.

Pure standard library: model, C generator, CLI and a local web GUI."""

from dis_configurator.model import Project, default_project

__all__ = ["Project", "default_project"]