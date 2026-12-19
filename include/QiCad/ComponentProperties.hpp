/// @file
/// What a component is, electrically: its resistance, rated voltage, tolerance,
/// part number and so on, read from a placed symbol's or footprint's fields.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"

namespace qicad {

    /// What a component is.
    enum class ComponentType {
        Assembly,            ///< An assembly.
        Attenuator,          ///< An attenuator.
        Isolator,            ///< An isolator.
        BridgeRectifier,     ///< A bridge rectifier.
        Battery,             ///< A battery.
        BatteryHolder,       ///< A battery holder.
        Capacitor,           ///< A capacitor.
        CircuitBreaker,      ///< A circuit breaker.
        CapacitorNetwork,    ///< A capacitor network.
        Diode,               ///< A diode.
        Thyristor,           ///< A thyristor.
        DelayLine,           ///< A delay line.
        DiodeNetwork,        ///< A diode network.
        Display,             ///< A display.
        Fuse,                ///< A fuse.
        FerriteBead,         ///< A ferrite bead.
        Fiducial,            ///< A fiducial.
        Filter,              ///< A filter.
        Generator,           ///< A generator.
        Oscillator,          ///< An oscillator.
        Hardware,            ///< Hardware: screws, standoffs and the like.
        Circulator,          ///< A circulator.
        DirectionalCoupler,  ///< A directional coupler.
        InfraredDiode,       ///< An infrared diode.
        Jack,                ///< A jack.
        Jumper,              ///< A jumper.
        Relay,               ///< A relay.
        Contactor,           ///< A contactor.
        Inductor,            ///< An inductor.
        Coil,                ///< A coil.
        LED,                 ///< A light-emitting diode.
        Loudspeaker,         ///< A loudspeaker.
        Buzzer,              ///< A buzzer.
        Motor,               ///< A motor.
        Microphone,          ///< A microphone.
        MechanicalPart,      ///< A mechanical part.
        OptoIsolator,        ///< An opto-isolator.
        Plug,                ///< A plug.
        Photodiode,          ///< A photodiode.
        Transistor,          ///< A transistor.
        Resistor,            ///< A resistor.
        ResistorNetwork,     ///< A resistor network.
        Thermistor,          ///< A thermistor.
        Varistor,            ///< A varistor.
        VariableResistor,    ///< A variable resistor.
        Switch,              ///< A switch.
        SparkArrestor,       ///< A spark arrestor.
        Thermocouple,        ///< A thermocouple.
        TestPoint,           ///< A test point.
        Transformer,         ///< A transformer.
        Tuner,               ///< A tuner.
        IntegratedCircuit,   ///< An integrated circuit.
        VacuumTube,          ///< A vacuum tube.
        VoltageRegulator,    ///< A voltage regulator.
        Crystal,             ///< A crystal.
        CeramicResonator,    ///< A ceramic resonator.
        PoweredOscillator,   ///< A powered oscillator.
        ZenerDiode,          ///< A zener diode.
    };

    /// The type's name as it is here, `BridgeRectifier`, which a `ComponentType`
    /// field may hold.
    [[nodiscard]] std::string_view to_string(ComponentType type) noexcept;

    /// The properties this library gives a meaning to.
    enum class ComponentProperty {
        Resistance,                  ///< In ohms.
        Capacitance,                 ///< In farads.
        Inductance,                  ///< In henries.
        Frequency,                   ///< In hertz.
        RatedVoltage,                ///< The most voltage it takes, in volts.
        RatedCurrent,                ///< The most current it takes, in amperes.
        SaturationCurrent,           ///< The current at which an inductor's core saturates, in amperes.
        PowerDissipation,            ///< The most power it gives off, in watts.
        Tolerance,                   ///< How far its value may be from the one marked, in percent.
        DcResistance,                ///< An inductor's resistance to direct current, in ohms.
        EquivalentSeriesResistance,  ///< The resistance a capacitor or a crystal acts as if it had in series, in ohms.
        LoadCapacitance,             ///< The capacitance a crystal is made to work with, in farads.
        TemperatureCoefficient,      ///< How its value changes with temperature, as text: `X7R`, say.
        Type,                        ///< Which type of its kind it is, as text.
        Composition,                 ///< What it is made of, as text.
        ManufacturerPartNumber,      ///< The manufacturer's part number, as text.
    };

    /// The field a property is best kept in: `Rated Voltage` for RatedVoltage.
    [[nodiscard]] std::string_view fieldName(ComponentProperty property) noexcept;

    /// A component's properties (the conventions are our own).  Each is read from
    /// the first of these that is there and not blank:
    ///
    /// 1. A field of its own.  Names match exactly, else ignoring case and
    ///    taking `_`, `-` and spaces alike.  Besides fieldName(), these are read,
    ///    in order:
    ///     * RatedVoltage: `Maximum Voltage`, `Max Voltage`, `Voltage Rating`,
    ///       and `Voltage`*;
    ///     * RatedCurrent: `Maximum Current`, `Max Current`, `Current Rating`,
    ///       and `Current`*;
    ///     * PowerDissipation: `Rated Power`, `Maximum Power`, `Max Power`,
    ///       `Power Rating`, and `Power`*;
    ///     * DcResistance: `DCR`; EquivalentSeriesResistance: `ESR`;
    ///     * TemperatureCoefficient: `Temperature Characteristic`, `Dielectric`;
    ///     * ManufacturerPartNumber (`MPN`): `Manufacturer Part Number`,
    ///       `Manufacturer Part`, `Mfr Part Number`, `Mfr Part`, `Part Number`.
    ///
    ///    (* Only of a component of a type listed under 2, or that has a resistance,
    ///    capacitance or inductance: a battery's Voltage is not a limit.)  Such
    ///    a field holds one quantity, with its unit or without.
    /// 2. Value, which may hold one quantity (`100µ`, `2R2`, `220µF`) or a
    ///    description of several (`1mF, 50V`, `10k 1% 1/4W`, `100n/50V X7R`),
    ///    parted by commas, semicolons, slashes or spaces.  Units say what
    ///    each is.  The one without a unit is the main quantity of its
    ///    componentType(): a Resistor's resistance, a Capacitor's capacitance, an
    ///    Inductor's inductance, a Fuse's rated current, a Crystal's frequency.
    ///    So it is for their relatives, but only when the type is stored, not
    ///    inferred: ResistorNetwork, VariableResistor and Thermistor;
    ///    CapacitorNetwork; Coil; CircuitBreaker; and CeramicResonator,
    ///    Oscillator and PoweredOscillator.  Of any other type it is nothing.
    ///    Words that are not quantities are passed over, but of those other
    ///    types (`LM317 2H`) they leave the Value unread.  Of a capacitor, inductor or crystal, ohms beside the main
    ///    quantity are its series resistance, not its Resistance, and farads
    ///    beside a crystal's frequency its load capacitance.
    ///
    /// A unit is believed over the type: `R1` with a Value of `100nF` has a
    /// capacitance of 1e-7, whether or not its type is stored.  Its resistance is
    /// an error while it is taken for a Resistor, as its Value gives none, and
    /// empty once its `ComponentType` field says Capacitor.  So a property being
    /// there does not tell what the component is: componentType() does.
    ///
    /// Type, Composition and ManufacturerPartNumber are never read from Value.
    /// Numbers are read as modification::parseQuantity() does, but units match
    /// ignoring case.
    class ComponentProperties {
    public:
        ComponentProperties() = default;

        /// Of the component called `reference`, whose fields are `fields`, by
        /// name, as they are shown.
        ComponentProperties(std::string reference, StringMap fields);

        /// The component's reference.
        [[nodiscard]] const std::string& reference() const noexcept { return _reference; }

        /// Its fields, by name, as they were given.
        [[nodiscard]] const StringMap& fields() const noexcept { return _fields; }

        /// The field called exactly `name`.
        [[nodiscard]] std::optional<std::string> field(const std::string& name) const;

        /// What the component is: the type its `ComponentType` field (or
        /// `Component Type`) names, as to_string() does but ignoring case,
        /// spaces, `_` and `-`.  Without one that names a type, it is inferred:
        /// from `Sim.Device` when that is `R`, `C` or `L`, else from what comes
        /// before the number in the reference, by IEEE 315-1975's class
        /// designation letters and others in common use (our own table).
        /// None when those do not tell.
        ///
        /// Inference takes the usual meaning of the letters: `D` is a Diode even
        /// if it is an LED, `RV` a Varistor though some use it for a
        /// VariableResistor, and `G` a Generator.
        [[nodiscard]] std::optional<ComponentType> componentType() const noexcept { return _type; }

        /// As above, setting `inferred` to whether the type was inferred: false
        /// when it is the one the field holds, or there is none.
        [[nodiscard]] std::optional<ComponentType> componentType(bool& inferred) const noexcept {
            inferred = _typeInferred;
            return _type;
        }

        /// `property` in SI base units, a tolerance as a fraction (`5%` is
        /// 0.05); none when nothing gives it.  Fails with
        /// ErrorCode::InvalidValue, naming the field and its text, when the
        /// field for it cannot be read, when Value gives it twice, or when it is the
        /// main quantity of its componentType() and a Value that is not blank
        /// does not give it.  Fails with ErrorCode::InvalidArgument for a property
        /// that is text: TemperatureCoefficient and those after it.
        [[nodiscard]] Result<std::optional<double>> quantity(ComponentProperty property) const;

        /// `property` as it is written: its field, or its part of Value.  None
        /// when nothing gives it, or Value does not give it clearly.
        [[nodiscard]] std::optional<std::string> text(ComponentProperty property) const;

        [[nodiscard]] Result<std::optional<double>> resistance() const { return quantity(ComponentProperty::Resistance); }    ///< Ohms.
        [[nodiscard]] Result<std::optional<double>> capacitance() const { return quantity(ComponentProperty::Capacitance); }  ///< Farads.
        [[nodiscard]] Result<std::optional<double>> inductance() const { return quantity(ComponentProperty::Inductance); }    ///< Henries.
        [[nodiscard]] Result<std::optional<double>> frequency() const { return quantity(ComponentProperty::Frequency); }      ///< Hertz.
        /// The most voltage it stands, in volts.
        [[nodiscard]] Result<std::optional<double>> ratedVoltage() const { return quantity(ComponentProperty::RatedVoltage); }
        [[nodiscard]] Result<std::optional<double>> ratedCurrent() const { return quantity(ComponentProperty::RatedCurrent); }            ///< Amperes.
        [[nodiscard]] Result<std::optional<double>> saturationCurrent() const { return quantity(ComponentProperty::SaturationCurrent); }  ///< Amperes.
        [[nodiscard]] Result<std::optional<double>> powerDissipation() const { return quantity(ComponentProperty::PowerDissipation); }    ///< Watts.
        [[nodiscard]] Result<std::optional<double>> tolerance() const { return quantity(ComponentProperty::Tolerance); }                  ///< A fraction.
        [[nodiscard]] Result<std::optional<double>> dcResistance() const { return quantity(ComponentProperty::DcResistance); }            ///< Ohms.
        [[nodiscard]] Result<std::optional<double>> equivalentSeriesResistance() const {                                                  ///< Ohms.
            return quantity(ComponentProperty::EquivalentSeriesResistance);
        }
        [[nodiscard]] Result<std::optional<double>> loadCapacitance() const { return quantity(ComponentProperty::LoadCapacitance); }  ///< Farads.
        /// `X7R`, `C0G`, `100ppm/°C`.
        [[nodiscard]] std::optional<std::string> temperatureCoefficient() const { return text(ComponentProperty::TemperatureCoefficient); }
        /// ComponentProperty::Type, as text.
        [[nodiscard]] std::optional<std::string> type() const { return text(ComponentProperty::Type); }
        /// ComponentProperty::Composition, as text.
        [[nodiscard]] std::optional<std::string> composition() const { return text(ComponentProperty::Composition); }
        /// ComponentProperty::ManufacturerPartNumber, as text.
        [[nodiscard]] std::optional<std::string> mpn() const { return text(ComponentProperty::ManufacturerPartNumber); }

        friend bool operator==(const ComponentProperties&, const ComponentProperties&) = default;

    private:
        /// Where a property was found.
        struct Reading {
            std::string field;
            std::string text;
            /// None for a text property, and one that cannot be read.
            std::optional<double> value;
            /// Why it cannot be read; empty when it can.
            std::string problem;

            friend bool operator==(const Reading&, const Reading&) = default;
        };

        void _readField(ComponentProperty property, bool general);
        [[nodiscard]] std::map<ComponentProperty, Reading> _valueReadings() const;

        std::string _reference;
        StringMap _fields;
        std::optional<ComponentType> _type;
        bool _typeInferred = false;
        std::map<ComponentProperty, Reading> _readings;
    };

}  // namespace qicad
