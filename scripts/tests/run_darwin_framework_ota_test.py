#! /usr/bin/env -S python3 -B

import io
import json
import logging
import time
from pathlib import Path
from subprocess import PIPE

import click
from chiptest.accessories import AppsRegister
from chiptest.darwin import DarwinExecutor
from chiptest.runner import Runner, SubprocessInfo, SubprocessKind
from chiptest.test_definition import App, ExecutionCapture
from chipyaml.paths_finder import PathsFinder

log = logging.getLogger(__name__)

TEST_NODE_ID = '0x12344321'
TEST_VID = '0xFFF1'
TEST_PID = '0x8001'
# The requestor asks for this BDX block size in the skip test.  Matter.framework allows up to 1024 bytes per block for a
# peer that is not known to use Thread, so this is the block size of the transfer.
TEST_BDX_BLOCK_SIZE = 1024


class DarwinToolRunner:
    def __init__(self, runner, application):
        self.process = None
        self.outpipe = None
        self.runner = runner
        self.lastLogIndex = 0
        self.application = application
        self.stdin = None

    def start(self):
        self.process, self.outpipe, errpipe = self.runner.RunSubprocess(self.application,
                                                                        name='DARWIN-TOOL',
                                                                        wait=False,
                                                                        stdin=PIPE)
        self.stdin = io.TextIOWrapper(self.process.stdin, line_buffering=True)

    def stop(self):
        if self.process:
            self.process.kill()

    def waitForMessage(self, message):
        log.debug("Waiting for '%s'", message)

        start_time = time.monotonic()
        ready, self.lastLogIndex = self.outpipe.CapturedLogContains(
            message, self.lastLogIndex)
        while not ready:
            if self.process.poll() is not None:
                died_str = f'Process died while waiting for {message}, returncode {self.process.returncode}'
                log.error(died_str)
                raise RuntimeError(died_str)
            if time.monotonic() - start_time > 10:
                raise TimeoutError(f'Timeout while waiting for {message}')
            time.sleep(0.1)
            ready, self.lastLogIndex = self.outpipe.CapturedLogContains(
                message, self.lastLogIndex)

        log.debug("Success waiting for: '%s'", message)


class InteractiveDarwinTool(DarwinToolRunner):
    def __init__(self, runner, prompt, application):
        self.prompt = prompt
        super().__init__(runner, application)

    def waitForPrompt(self):
        self.waitForMessage(self.prompt)

    def sendCommand(self, command):
        log.debug("Sending command '%s'", command)
        print(command, file=self.stdin)
        self.waitForPrompt()


@click.group(chain=True)
@click.pass_context
def main(context):
    pass


@main.command(
    'run', help='Execute the test')
@click.option(
    '--darwin-framework-tool',
    help="what darwin-framework-tool to use")
@click.option(
    '--ota-requestor-app',
    help='what ota requestor app to use')
@click.option(
    '--ota-data-file',
    required=True,
    help='The file to use to store our OTA data.  This file does not need to exist.')
@click.option(
    '--ota-image-file',
    required=True,
    help='The file to use to store the OTA image we plan to send.  This file does not need to exist.')
@click.option(
    '--ota-destination-file',
    required=True,
    help='The destination file to use for the requestor\'s download.  This file does not need to exist.')
@click.option(
    '--ota-candidate-file',
    required=True,
    help='The file to use for our OTA candidate JSON.  This file does not need to exist.')
@click.option(
    '--bdx-skip-after-first-block',
    type=int,
    default=None,
    help='If set, the requestor sends a BDX BlockQueryWithSkip that skips this many bytes after the first block, '
    'and the test checks the bytes served after the skip and that the requestor rejects the download.')
@click.pass_context
def cmd_run(context, darwin_framework_tool, ota_requestor_app, ota_data_file, ota_image_file, ota_destination_file,
            ota_candidate_file, bdx_skip_after_first_block):
    paths_finder = PathsFinder()

    if darwin_framework_tool is None:
        darwin_framework_tool = paths_finder.get('darwin-framework-tool')
    if ota_requestor_app is None:
        ota_requestor_app = paths_finder.get('chip-ota-requestor-app')

    if darwin_framework_tool is not None:
        darwin_framework_tool = SubprocessInfo(kind=SubprocessKind.TOOL, path=Path(darwin_framework_tool))

    # A copy the requestor keeps of a skipped download; remove one left over from an earlier run.
    Path(f'{ota_destination_file}.skipped').unlink(missing_ok=True)

    if bdx_skip_after_first_block is None:
        ota_data = "This is some test OTA data"
        ota_requestor_args = ('--otaDownloadPath', ota_destination_file)
    else:
        # Several blocks long, so that blocks follow the skip, and with no repeating pattern, so that data read from the
        # wrong position does not match.
        ota_data = "".join(f"{i:08d}" for i in range(800))
        ota_requestor_args = ('--otaDownloadPath', ota_destination_file,
                              '--maxBDXBlockSize', str(TEST_BDX_BLOCK_SIZE),
                              '--bdxSkipAfterFirstBlock', str(bdx_skip_after_first_block))

    if ota_requestor_app is not None:
        ota_requestor_app = SubprocessInfo(kind=SubprocessKind.APP, path=Path(ota_requestor_app),
                                           args=ota_requestor_args)

    runner = Runner(executor=DarwinExecutor())
    runner.capture_delegate = ExecutionCapture()

    apps_register = AppsRegister()
    apps_register.init()

    darwin_tool = None

    try:
        apps_register.create_ota_image(ota_image_file, ota_data_file, ota_data, vid=TEST_VID, pid=TEST_PID)
        json_data = {
            "deviceSoftwareVersionModel": [{
                "vendorId": int(TEST_VID, 16),
                "productId": int(TEST_PID, 16),
                "softwareVersion": 2,
                "softwareVersionString": "2.0",
                "cDVersionNumber": 18,
                "softwareVersionValid": True,
                "minApplicableSoftwareVersion": 0,
                "maxApplicableSoftwareVersion": 100,
                "otaURL": ota_image_file
            }]
        }
        with open(ota_candidate_file, "w") as f:
            json.dump(json_data, f)

        requestor_app = App(runner, ota_requestor_app)
        apps_register.add('default', requestor_app)

        requestor_app.start()

        pairing_cmd = darwin_framework_tool.with_args('pairing', 'code', TEST_NODE_ID, requestor_app.setupCode)
        runner.RunSubprocess(pairing_cmd, name='PAIR', dependencies=[apps_register])

        # pairing get-commissioner-node-id does not seem to work right in interactive mode for some reason
        darwin_tool = DarwinToolRunner(runner, darwin_framework_tool.with_args('pairing', 'get-commissioner-node-id'))
        darwin_tool.start()
        darwin_tool.waitForMessage(": Commissioner Node Id")
        nodeIdLine = darwin_tool.outpipe.FindLastMatchingLine('.*: Commissioner Node Id (0x[0-9A-F]+)')
        if not nodeIdLine:
            raise RuntimeError("Unable to find commissioner node id")
        commissionerNodeId = nodeIdLine.group(1)
        darwin_tool.stop()

        prompt = "WAITING FOR COMMANDS NOW"
        darwin_tool = InteractiveDarwinTool(runner, prompt, darwin_framework_tool.with_args(
            "interactive", "start", "--additional-prompt", prompt))
        darwin_tool.start()

        darwin_tool.waitForPrompt()

        darwin_tool.sendCommand(f"otasoftwareupdateapp candidate-file-path {ota_candidate_file}")
        darwin_tool.sendCommand("otasoftwareupdateapp set-reply-params --status 0")
        darwin_tool.sendCommand(f"otasoftwareupdaterequestor announce-otaprovider {commissionerNodeId} 0 0 0 {TEST_NODE_ID} 0")

        if bdx_skip_after_first_block is None:
            # Now wait for the OTA download to finish, and make sure the right thing was downloaded.
            requestor_app.waitForMessage(f"OTA image downloaded to {ota_destination_file}")
            apps_register.compare_files(ota_data_file, ota_destination_file)
        else:
            # The skipped bytes are missing from the download, so the image does not match the payload size and digest
            # in its header. The requestor ends the download as failed and discards the image instead of asking to apply it.
            # Before discarding it, it keeps a copy at <destination>.skipped, which shows the bytes the provider served.
            requestor_app.waitForMessage(f"OTA image {ota_destination_file} failed its checks")
            # The image is discarded right after that message, so this loop ends within a poll or two; 10 s is only a cap.
            deadline = time.monotonic() + 10
            while Path(ota_destination_file).exists() and time.monotonic() < deadline:
                time.sleep(0.1)
            if Path(ota_destination_file).exists():
                raise RuntimeError(f'{ota_destination_file} was kept after the download failed its checks')

            # The requestor removes the image header from the start of the first block, then writes everything it
            # receives, so the skipped bytes are missing from the download.
            skipped_copy = Path(f'{ota_destination_file}.skipped')
            raw_data = Path(ota_data_file).read_bytes()
            header_size = len(Path(ota_image_file).read_bytes()) - len(raw_data)
            skip_start = TEST_BDX_BLOCK_SIZE - header_size
            expected_data = raw_data[:skip_start] + raw_data[skip_start + bdx_skip_after_first_block:]
            if skipped_copy.read_bytes() != expected_data:
                raise RuntimeError(f'{skipped_copy} does not match {ota_data_file} with the skipped bytes removed')
            log.warning("The requestor rejected the download that is missing the skipped bytes and discarded it, "
                        "and the provider served the bytes after the skip")

    except Exception:
        log.error("!!!!!!!!!!!!!!!!!!!! ERROR !!!!!!!!!!!!!!!!!!!!!!")
        runner.capture_delegate.LogContents()
        raise
    finally:
        if darwin_tool is not None:
            darwin_tool.stop()
        apps_register.kill_all()
        apps_register.factory_reset_all()
        apps_register.remove_all()
        apps_register.uninit()


if __name__ == '__main__':
    main(auto_envvar_prefix='CHIP')
