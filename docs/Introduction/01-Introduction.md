# Introduction

RAYX traces synchrotron radiation through beamlines at electron storage rings. Its core is _rayx-lib_, a C++ library: a
program describes a beamline, or imports one designed in RAY-UI (.rml), traces it, and gets back every interaction of
every ray with the beamline's sources and elements.

A beamline is a list of sources and elements. A source emits rays: a point source draws them from distributions, a
product source steps through given values, and an undulator and a dipole model those sources. An element is a surface
of a given shape, bounded by an area, that acts on the rays hitting it: a mirror or a foil with its coating, a grating,
a reflection zone plate, a crystal, a slit, or a detector. Each ray carries its electric field, so phase and
polarization are traced along with position, direction and energy.

rayx traces on NVIDIA GPUs with CUDA, on all cores of the CPU with OpenMP, or on a single CPU thread, whichever the
build and the machine provide.

[Getting Started](03-Getting-Started.md) shows a first program, [Using rayx in your project](02-How-to-install.md) how
to build it.

For Python, the [rayx Python bindings](https://pypi.org/project/rayx/) offer beamline scripting and automated tracing;
they are still changing.
