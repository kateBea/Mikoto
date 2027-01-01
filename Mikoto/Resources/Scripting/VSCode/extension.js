// The debugger itself is in the Mikoto editor. This only says where: at a port on this computer.
// https://code.visualstudio.com/api/extension-guides/debugger-extension
const vscode = require( "vscode" );

const TYPE = "mikoto";
const DEFAULT_PORT = 4712;

exports.activate = function ( context ) {
    context.subscriptions.push( vscode.debug.registerDebugAdapterDescriptorFactory( TYPE, {
        createDebugAdapterDescriptor( session ) {
            return new vscode.DebugAdapterServer( session.configuration.port ?? DEFAULT_PORT, "127.0.0.1" );
        },
    } ) );

    // F5 without a launch.json.
    context.subscriptions.push( vscode.debug.registerDebugConfigurationProvider( TYPE, {
        resolveDebugConfiguration( folder, configuration ) {
            return configuration.type ? configuration : { type: TYPE, request: "attach", name: "Mikoto editor", port: DEFAULT_PORT };
        },
    } ) );
};

exports.deactivate = function () {};
