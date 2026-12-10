# RAYX Output

A trace returns its events as `rayx::Rays`, one column per attribute. `rayx::writeCsv` and `rayx::writeH5` write them to
a file with the same columns, named as below. An event is a ray emitted at a source or hitting an element.

## Columns

- **path_id**: the ray, numbered over the rays of the trace
- **path_event_id**: counts the events of a ray up from 0, the emission at the source
- **position_x**, **position_y**, **position_z** [mm]: where the event happened, in the frame of its object
- **direction_x**, **direction_y**, **direction_z**: the unit vector the ray leaves the event with, in the frame of its
  object
- **electric_field_x**, **electric_field_y**, **electric_field_z**: the complex amplitude of the ray's electric
  field, in the frame of its object. $|E|^2$ is the ray's intensity
- **optical_path_length** [mm]: the distance the ray has travelled, summed from event to event
- **energy** [eV]: the photon energy, which no element changes
- **order**: the diffraction order at the event's element: a grating's or zone plate's order, 0 for other elements
- **object_id**: the index of the event's object in the beamline, sources included
- **source_id**: the source that emitted the ray
- **event_type**: what happened, see [Events](../Model/07_Events.md)
- **rng_ctr**: the state of the ray's random numbers

`rayx/detail/Rays.h` documents each of them.

## csv

One column per recorded attribute, a complex one as two columns `<name> (real)` and `<name> (imag)`, the event type by
name.

## hdf5

Available when rayx is built with HDF5 (`RAYX_H5_ENABLED`). The layout is kept stable, so that files stay readable
across versions:

- `rayx/events/<attribute>`: one dataset per recorded attribute; a complex attribute as a compound `{r, i}`, the event
  type as an enum of its names
- `rayx/num_events`: the number of events
- `rayx/object_names`: the names of the beamline's objects, indexed by object id
