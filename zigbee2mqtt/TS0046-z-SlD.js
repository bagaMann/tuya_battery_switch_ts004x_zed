import * as m from 'zigbee-herdsman-converters/lib/modernExtend';
import * as exposes_1 from 'zigbee-herdsman-converters/lib/exposes';
import * as reporting from 'zigbee-herdsman-converters/lib/reporting';
import * as utils_1 from 'zigbee-herdsman-converters/lib/utils';
import * as logger from 'zigbee-herdsman-converters/lib/logger';

const batteryReporting = {min: 3600, max: 14400, change: 0};

const attrSwitchType = 0xf000;
const attrDeviceModelNumber = 0xf002;
const attrCoverPosition = 0xf003;
const attrSceneId = 0xf000;
const attrGroupId = 0xf001;
const endpointNames = ["1", "2", "3", "4", "5", "6"];
const switchTypes = {
    toggle: 0,
    momentary: 1,
    multifunction: 2,
    brightness_level: 3,
    brightness_level_up: 4,
    brightness_level_down: 5,
    color_temperature: 6,
    color_temperature_up: 7,
    color_temperature_down: 8,
    scene: 9,
    cover: 10,
    cover_open: 11,
    cover_close: 12,
    cover_stop: 13,
    cover_position: 14,
};

function coverPositionAction() {
    const actions = endpointNames.map((endpoint) => `cover_position_${endpoint}`);
    return {
        isModernExtend: true,
        exposes: [exposes_1.presets.action(actions)],
        fromZigbee: [{
            cluster: "closuresWindowCovering",
            type: ["commandGoToLiftPercentage"],
            convert: (model, msg, publish, options, meta) => {
                if (utils_1.hasAlreadyProcessedMessage(msg, model)) return;
                const action = utils_1.postfixWithEndpointName("cover_position", msg, model, meta);
                const payload = {action, action_position: 100 - msg.data.percentageliftvalue};
                utils_1.addActionGroup(payload, msg, model);
                return payload;
            },
        }],
    };
}

function localActionExtend(args = {}) {
    const { localAction = ["hold", "single", "double", "triple", "quadruple", "quintuple", "release"], 
            bind = true,
            reporting = true, 
            reportingConfig = {"min": 10, "max": 0, change: 1},
            endpointNames = undefined } = args;
    let actions = localAction;
    if (endpointNames) {
        actions = localAction.flatMap((c) => endpointNames.map((e) => `${c}_${e}`));
    }
    const exposes = [exposes_1.presets.enum("action", exposes_1.access.STATE, actions)];
    const attribute = "presentValue";

    
    const actionPayloadLookup = {
      0: "hold",
      1: "single",
      2: "double",
      3: "triple",
      4: "quadruple",
      5: "quintuple",
      255: "release",
    };

    const fromZigbee = [
        {
            cluster: "genMultistateInput",
            type: ["attributeReport", "readResponse"],
            convert: (model, msg, publish, options, meta) => {
                if ((0, utils_1.hasAlreadyProcessedMessage)(msg, model))
                    return;
                const data = msg.data;
                //logger.logger.info('msg.data: ' + data[attribute]);
                if (data[attribute] == 300)
                    return "N/A";
                const payload = { action: (0, utils_1.postfixWithEndpointName)(actionPayloadLookup[data[attribute]], msg, model, meta) };
                return payload;
            },
        },
    ];
    const result = { exposes, fromZigbee, isModernExtend: true };
    if (reporting)
        result.configure = [m.setupConfigureForBinding("genMultistateInput", "input", endpointNames),
                            m.setupConfigureForReporting("genMultistateInput", attribute, {config: reportingConfig, access: exposes_1.access.GET, endpointNames})];
    else if (bind) result.configure = [m.setupConfigureForBinding("genMultistateInput", "input", endpointNames)];

    return result;

}

export default {
        zigbeeModel: ["TS0046-z-SlD"],
        model: "TS0046-z-SlD",
        vendor: "Slacky-DIY",
        description: "Tuya wireless switch with 6 buttons with custom firmware",
        extend: [
            m.deviceAddCustomCluster("genOnOffSwitchCfg", {
                name: "genOnOffSwitchCfg",
                ID: 0x0007,
                attributes: {
                    customSwitchType: {
                        name: "customSwitchType",
                        ID: attrSwitchType,
                        type: 0x30,
                        write: true,
                        max: 0xff,
                    },
                    coverPosition: {
                        name: "coverPosition",
                        ID: attrCoverPosition,
                        type: 0x20,
                        write: true,
                        max: 100,
                    },
                    customDeviceModelNumber: {
                        name: "customDeviceModelNumber",
                        ID: attrDeviceModelNumber,
                        type: 0x30,
                        write: true,
                        max: 0xff,
                    },
                },
                commands: {},
                commandsResponse: {},
            }),
            m.deviceAddCustomCluster("genScenes", {
                name: "genScenes",
                ID: 0x0005,
                attributes: {
                    customSceneId: {
                        name: "customSceneId",
                        ID: attrSceneId,
                        type: 0x20,
                        write: true,
                        max: 0xff,
                    },
                    customGroupId: {
                        name: "customGroupId",
                        ID: attrGroupId,
                        type: 0x21,
                        write: true,
                        max: 0xffff,
                    },
                },
                commands: {},
                commandsResponse: {},
            }),
            m.deviceAddCustomCluster("genLevelCtrl", {
                name: "genLevelCtrl",
                ID: 0x0008,
                attributes: {
                    minLevel: {
                        name: "minLevel",
                        ID: 0x0002,
                        type: 0x20,
                        write: true,
                        max: 0xff,
                    },
                    maxLevel: {
                        name: "maxLevel",
                        ID: 0x0003,
                        type: 0x20,
                        write: true,
                        max: 0xff,
                    },
                },
                commands: {},
                commandsResponse: {},
            }),
            m.deviceEndpoints({endpoints: {"1": 1, "2": 2, "3": 3, "4": 4, "5": 5, "6": 6}}),
            m.battery({
                percentageReportingConfig: batteryReporting,
            }),
            m.commandsOnOff({endpointNames: ["1", "2", "3", "4", "5", "6"]}),
            localActionExtend({
                endpointNames: ["1", "2", "3", "4", "5", "6"],
                reporting: false,
            }),
            m.commandsLevelCtrl({endpointNames: ["1", "2", "3", "4", "5", "6"]}),
            m.enumLookup({
                name: "switch_actions",
                endpointName: "1",
                lookup: {off: 0, on: 1, toggle: 2},
                cluster: "genOnOffSwitchCfg",
                attribute: "switchActions",
                description: "Actions switch",
            }),
            m.enumLookup({
                name: "switch_actions",
                endpointName: "2",
                lookup: {off: 0, on: 1, toggle: 2},
                cluster: "genOnOffSwitchCfg",
                attribute: "switchActions",
                description: "Actions switch",
            }),
            m.enumLookup({
                name: "switch_actions",
                endpointName: "3",
                lookup: {off: 0, on: 1, toggle: 2},
                cluster: "genOnOffSwitchCfg",
                attribute: "switchActions",
                description: "Actions switch",
            }),
            m.enumLookup({
                name: "switch_actions",
                endpointName: "4",
                lookup: {off: 0, on: 1, toggle: 2},
                cluster: "genOnOffSwitchCfg",
                attribute: "switchActions",
                description: "Actions switch",
            }),
            m.enumLookup({
                name: "switch_actions",
                endpointName: "5",
                lookup: {off: 0, on: 1, toggle: 2},
                cluster: "genOnOffSwitchCfg",
                attribute: "switchActions",
                description: "Actions switch",
            }),
            m.enumLookup({
                name: "switch_actions",
                endpointName: "6",
                lookup: {off: 0, on: 1, toggle: 2},
                cluster: "genOnOffSwitchCfg",
                attribute: "switchActions",
                description: "Actions switch",
            }),
            ...endpointNames.map((endpointName) => m.enumLookup({
                name: "switch_type",
                endpointName,
                lookup: switchTypes,
                cluster: "genOnOffSwitchCfg",
                attribute: "customSwitchType",
                description: "Switch type",
            })),
            m.commandsWindowCovering({endpointNames, bind: false}),
            coverPositionAction(),
            m.numeric({
                name: "cover_position",
                endpointNames,
                access: "ALL",
                cluster: "genOnOffSwitchCfg",
                attribute: "coverPosition",
                description: "Preset for cover_position mode (0% closed, 100% open)",
                unit: "%",
                valueMin: 0,
                valueMax: 100,
                valueStep: 1,
            }),
            m.commandsScenes({endpointNames: ["1", "2", "3", "4", "5", "6"]}),
            m.numeric({
                name: "scene_id",
                endpointNames: ["1", "2", "3", "4", "5", "6"],
                access: "ALL",
                cluster: "genScenes",
                attribute: "customSceneId",
                description: "Scene ID",
            }),
            m.numeric({
                name: "group_id",
                endpointNames: ["1", "2", "3", "4", "5", "6"],
                access: "ALL",
                cluster: "genScenes",
                attribute: "customGroupId",
                description: "Group ID for scenes",
            }),
            m.numeric({
                name: "min_level",
                endpointNames,
                access: "ALL",
                cluster: "genLevelCtrl",
                attribute: "minLevel",
                valueMin: 1,
                valueMax: 255,
                description: "Minimum level when decreasing",
            }),
            m.numeric({
                name: "max_level",
                endpointNames,
                access: "ALL",
                cluster: "genLevelCtrl",
                attribute: "maxLevel",
                valueMin: 1,
                valueMax: 255,
                description: "Maximum level when increasing",
            }),
        ],
        meta: {},
        ota: true,
};
