//
// Copyright (c) 2026 Project CHIP Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//

// Fake "otbr" ubus object, standing in for the OpenThread border router agent.
//
// Controlled via JSON lines on stdin:
//   {"set": {...}}              merge fields into the status (e.g. BorderAgentId,
//                               ActiveDataset as hex strings, Attached as bool)
//   {"notify": "<type>"}        send a notification carrying the current status
//   {"provision_status": <n>}   ubus status code returned by "provision" (default 0)
//   {"remove": true}            remove the object from the bus
//   {"publish": true}           publish it again
// Reports events as JSON lines on stdout: ready, status, provision, error.
// Exits when stdin is closed.
'use strict';

import { connect } from 'ubus';
import * as uloop from 'uloop';
import { stdin, stdout } from 'fs';

let status = {};
let provision_status = 0;
let otbr_object = null;

function emit(ev) {
	stdout.write(sprintf('%J\n', ev));
	stdout.flush();
}

uloop.init();
let conn = connect();
if (!conn) {
	emit({ event: 'error', message: 'ubus connect failed' });
	exit(1);
}

function publish() {
	otbr_object = conn.publish('otbr', {
		status: {
			call: function(req) {
				emit({ event: 'status' });
				return status;
			},
		},
		provision: {
			args: { dataset: '' },
			call: function(req) {
				emit({ event: 'provision', args: req.args });
				if (provision_status != 0) {
					return provision_status;
				}
				return { Error: 0 };
			},
		},
	});
	if (!otbr_object) {
		emit({ event: 'error', message: 'publish failed' });
	}
}

function handle(cmd) {
	if (cmd.set) {
		for (let k, v in cmd.set) {
			status[k] = v;
		}
	}
	if ('provision_status' in cmd) {
		provision_status = cmd.provision_status;
	}
	if (cmd.remove && otbr_object) {
		otbr_object.remove();
		otbr_object = null;
	}
	if (cmd.publish && !otbr_object) {
		publish();
	}
	if (cmd.notify && otbr_object) {
		otbr_object.notify(cmd.notify, status);
	}
	emit({ event: 'done' });
}

uloop.handle(stdin, function() {
	let line = stdin.read('line');
	if (!length(line)) {
		uloop.end();
		return;
	}
	let cmd = json(line);
	if (type(cmd) != 'object') {
		emit({ event: 'error', message: 'bad command' });
		return;
	}
	handle(cmd);
}, uloop.ULOOP_READ);

publish();
emit({ event: 'ready' });
uloop.run();
