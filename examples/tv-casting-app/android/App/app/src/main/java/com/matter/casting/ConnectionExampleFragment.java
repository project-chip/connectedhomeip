/*
 *   Copyright (c) 2024-2026 Project CHIP Authors
 *   All rights reserved.
 *
 *   Licensed under the Apache License, Version 2.0 (the "License");
 *   you may not use this file except in compliance with the License.
 *   You may obtain a copy of the License at
 *
 *       http://www.apache.org/licenses/LICENSE-2.0
 *
 *   Unless required by applicable law or agreed to in writing, software
 *   distributed under the License is distributed on an "AS IS" BASIS,
 *   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *   See the License for the specific language governing permissions and
 *   limitations under the License.
 */
package com.matter.casting;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.TextView;
import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import com.chip.casting.R;
import com.matter.casting.core.CastingApp;
import com.matter.casting.core.CastingPlayer;
import com.matter.casting.support.CommissionerDeclaration;
import com.matter.casting.support.ConnectionCallbacks;
import com.matter.casting.support.IdentificationDeclarationOptions;
import com.matter.casting.support.MatterCallback;
import com.matter.casting.support.MatterError;
import com.matter.casting.support.TargetAppInfo;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.Executors;

/** A {@link Fragment} to Verify or establish a connection with a selected Casting Player. */
public class ConnectionExampleFragment extends Fragment {
  private static final String TAG = ConnectionExampleFragment.class.getSimpleName();
  // Time (in sec) to keep the commissioning window open, if commissioning is required.
  // Must be >= 3 minutes.
  private static final short MIN_CONNECTION_TIMEOUT_SEC = 3 * 60;
  private static final Integer DESIRED_TARGET_APP_VENDOR_ID = 65521;
  private static final long DEFAULT_COMMISSIONER_GENERATED_PASSCODE = 12345678;
  private static final int DEFAULT_DISCRIMINATOR_FOR_CGP_FLOW = 0;
  private static final long CHIP_ERROR_INVALID_PASE_PARAMETER = 0x38;
  private static final long FIXED_PASSCODE_FAILURE_DECLARATION_GRACE_PERIOD_MS = 1000;
  private static final Map<String, Long> rejectedFixedPasscodes = new ConcurrentHashMap<>();
  private final CastingPlayer targetCastingPlayer;
  private final boolean useCommissionerGeneratedPasscode;
  private final boolean supportsFixedPasscodeCommissioning;
  private final Long rememberedFixedPasscode;
  private final Object commissionableDataLock = new Object();
  private final Handler mainHandler = new Handler(Looper.getMainLooper());
  private volatile boolean fixedPasscodeCommissioningSelected;
  private boolean fixedPasscodeCommissioningDataConfigured;
  private volatile boolean fixedPasscodeAuthenticationFailed;
  private volatile boolean fixedPasscodePaseFailureObserved;
  private Runnable pendingFixedPasscodeFailure;
  private boolean fragmentStopped;
  private final long originalSetupPasscode;
  private final int originalDiscriminator;
  private TextView connectionFragmentStatusTextView;
  private TextView commissionerDeclarationErrorTextView;
  private Button connectionFragmentNextButton;
  private AlertDialog passcodeDialog;

  public ConnectionExampleFragment(
      CastingPlayer targetCastingPlayer,
      boolean useCommissionerGeneratedPasscode,
      Long fixedPasscodeCommissioningPasscode) {
    Log.i(
        TAG,
        "ConnectionExampleFragment() Target CastingPlayer ID: "
            + targetCastingPlayer.getDeviceId()
            + ", useCommissionerGeneratedPasscode: "
            + useCommissionerGeneratedPasscode
            + ", supportsFixedPasscodeCommissioning: "
            + (fixedPasscodeCommissioningPasscode != null));
    this.targetCastingPlayer = targetCastingPlayer;
    this.useCommissionerGeneratedPasscode = useCommissionerGeneratedPasscode;
    Long rejectedFixedPasscode = rejectedFixedPasscodes.get(targetCastingPlayer.getDeviceId());
    this.rememberedFixedPasscode =
        fixedPasscodeCommissioningPasscode == null
                || fixedPasscodeCommissioningPasscode.equals(rejectedFixedPasscode)
            ? null
            : fixedPasscodeCommissioningPasscode;
    this.supportsFixedPasscodeCommissioning = rememberedFixedPasscode != null;
    this.originalSetupPasscode =
        InitializationExample.commissionableDataProvider.get().getSetupPasscode();
    this.originalDiscriminator =
        InitializationExample.commissionableDataProvider.get().getDiscriminator();
  }

  /**
   * Use this factory method to create a new instance of this fragment using the provided
   * parameters.
   *
   * @return A new instance of fragment ConnectionExampleFragment.
   */
  public static ConnectionExampleFragment newInstance(
      CastingPlayer castingPlayer,
      Boolean useCommissionerGeneratedPasscode,
      Long fixedPasscodeCommissioningPasscode) {
    Log.i(TAG, "newInstance()");
    return new ConnectionExampleFragment(
        castingPlayer, useCommissionerGeneratedPasscode, fixedPasscodeCommissioningPasscode);
  }

  @Override
  public void onCreate(Bundle savedInstanceState) {
    super.onCreate(savedInstanceState);
    Log.i(TAG, "onCreate()");
  }

  @Override
  public View onCreateView(
      LayoutInflater inflater, ViewGroup container, Bundle savedInstanceState) {
    Log.i(TAG, "onCreateView()");
    // Inflate the layout for this fragment
    return inflater.inflate(R.layout.fragment_matter_connection_example, container, false);
  }

  @Override
  public void onViewCreated(View view, @Nullable Bundle savedInstanceState) {
    super.onViewCreated(view, savedInstanceState);
    Log.i(TAG, "onViewCreated()");

    connectionFragmentStatusTextView = getView().findViewById(R.id.connectionFragmentStatusText);
    commissionerDeclarationErrorTextView =
        getView().findViewById(R.id.commissionerDeclarationErrorTextView);
    if (supportsFixedPasscodeCommissioning && useCommissionerGeneratedPasscode) {
      connectionFragmentStatusTextView.setText(
          "Requesting Fixed Passcode Commissioning from Casting Player with device name: "
              + targetCastingPlayer.getDeviceName()
              + "\n\nIf Fixed Passcode Commissioning is not selected, requesting "
              + "CastingPlayer/Commissioner-Generated passcode commissioning.");
    } else if (useCommissionerGeneratedPasscode) {
      connectionFragmentStatusTextView.setText(
          "Verifying or establishing connection with Casting Player with device name: "
              + targetCastingPlayer.getDeviceName()
              + "\n\nAttempting CastingPlayer/Commissioner-Generated passcode commissioning.");
    } else if (supportsFixedPasscodeCommissioning) {
      connectionFragmentStatusTextView.setText(
          "Verifying or establishing a connection with Fixed Passcode Commissioning support: "
              + targetCastingPlayer.getDeviceName()
              + "\n\nIf Fixed Passcode Commissioning is not selected, use this setup Passcode: "
              + InitializationExample.commissionableDataProvider.get().getSetupPasscode()
              + "\nDiscriminator: "
              + InitializationExample.commissionableDataProvider.get().getDiscriminator());
    } else {
      connectionFragmentStatusTextView.setText(
          "Verifying or establishing connection with Casting Player with device name: "
              + targetCastingPlayer.getDeviceName()
              + "\nClient/Commissionee-Generated Setup Passcode: "
              + InitializationExample.commissionableDataProvider.get().getSetupPasscode()
              + "\nDiscriminator: "
              + InitializationExample.commissionableDataProvider.get().getDiscriminator());
    }

    connectionFragmentNextButton = getView().findViewById(R.id.connectionFragmentNextButton);
    Callback callback = (ConnectionExampleFragment.Callback) this.getActivity();
    connectionFragmentNextButton.setOnClickListener(
        v -> {
          Log.i(TAG, "onViewCreated() NEXT clicked. Calling handleConnectionComplete()");
          callback.handleConnectionComplete(targetCastingPlayer, useCommissionerGeneratedPasscode);
        });

    Executors.newSingleThreadExecutor()
        .submit(
            () -> {
              Log.d(TAG, "onViewCreated() calling CastingPlayer.verifyOrEstablishConnection()");

              IdentificationDeclarationOptions idOptions;
              TargetAppInfo targetAppInfo = new TargetAppInfo(DESIRED_TARGET_APP_VENDOR_ID);

              if (useCommissionerGeneratedPasscode) {
                // Set commissionerPasscode to true for CastingPlayer/Commissioner-Generated
                // passcode commissioning.
                idOptions =
                    new IdentificationDeclarationOptions(
                        false,
                        false,
                        true,
                        false,
                        false,
                        0,
                        supportsFixedPasscodeCommissioning,
                        false);
                Log.d(
                    TAG,
                    "onViewCreated() calling CastingPlayer.verifyOrEstablishConnection() Target Content Application Vendor ID: "
                        + targetAppInfo.getVendorId()
                        + ", useCommissionerGeneratedPasscode: "
                        + useCommissionerGeneratedPasscode);
              } else if (supportsFixedPasscodeCommissioning) {
                int passcodeLength =
                    String.valueOf(
                            Math.abs(
                                InitializationExample.commissionableDataProvider
                                    .get()
                                    .getSetupPasscode()))
                        .length();
                idOptions =
                    new IdentificationDeclarationOptions(
                        false, false, false, false, false, passcodeLength, true, false);
                Log.d(
                    TAG,
                    "Advertising Fixed Passcode Commissioning support to CastingPlayer "
                        + targetCastingPlayer.getDeviceId());
              } else {
                int passcodeLength =
                    String.valueOf(
                            Math.abs(
                                InitializationExample.commissionableDataProvider
                                    .get()
                                    .getSetupPasscode()))
                        .length();
                idOptions =
                    new IdentificationDeclarationOptions(
                        false, false, false, false, false, passcodeLength, false, false);
                Log.d(
                    TAG,
                    "onViewCreated() calling CastingPlayer.verifyOrEstablishConnection() Target Content Application Vendor ID: "
                        + targetAppInfo.getVendorId());
              }

              idOptions.addTargetAppInfo(targetAppInfo);

              ConnectionCallbacks connectionCallbacks =
                  new ConnectionCallbacks(
                      new MatterCallback<Void>() {
                        @Override
                        public void handle(Void v) {
                          cancelPendingFixedPasscodeFailure();
                          boolean usedFixedPasscodeCommissioning =
                              fixedPasscodeCommissioningSelected;
                          boolean usedCommissionerGeneratedPasscode =
                              useCommissionerGeneratedPasscode && !usedFixedPasscodeCommissioning;
                          if (usedFixedPasscodeCommissioning) {
                            rejectedFixedPasscodes.remove(targetCastingPlayer.getDeviceId());
                          }
                          restoreCommissionableData();
                          Log.i(
                              TAG,
                              "Successfully connected to CastingPlayer with deviceId: "
                                  + targetCastingPlayer.getDeviceId()
                                  + ", useCommissionerGeneratedPasscode: "
                                  + usedCommissionerGeneratedPasscode);
                          getActivity()
                              .runOnUiThread(
                                  () -> {
                                    connectionFragmentStatusTextView.setText(
                                        "Successfully connected to Casting Player with device name: "
                                            + targetCastingPlayer.getDeviceName()
                                            + "\n\nUsed CastingPlayer Passcode: "
                                            + usedCommissionerGeneratedPasscode
                                            + "\nUsed Fixed Passcode Commissioning: "
                                            + usedFixedPasscodeCommissioning
                                            + "\n\n");
                                    connectionFragmentNextButton.setEnabled(true);
                                  });
                        }
                      },
                      new MatterCallback<MatterError>() {
                        @Override
                        public void handle(MatterError err) {
                          Log.e(TAG, "CastingPlayer connection failed: " + err);
                          if (err.getErrorCode() == CHIP_ERROR_INVALID_PASE_PARAMETER
                              && (fixedPasscodeCommissioningSelected
                                  || fixedPasscodePaseFailureObserved
                                  || fixedPasscodeAuthenticationFailed)) {
                            if (fixedPasscodeAuthenticationFailed) {
                              return;
                            }
                            waitForFixedPasscodeAuthenticationFailureDeclaration(err);
                            return;
                          }
                          cancelPendingFixedPasscodeFailure();
                          restoreCommissionableData();
                          getActivity()
                              .runOnUiThread(
                                  () -> {
                                    connectionFragmentStatusTextView.setText(
                                        "Casting Player connection failed due to: " + err + "\n\n");
                                  });
                        }
                      },
                      null);

              // The CommissionerDeclaration callback is optional and only needed for the
              // CastingPlayer/Commissioner-Generated
              // passcode commissioning flow. However, if we want to know when the
              // CastingPlayer/Commissioner user
              // has cancelled the connection attempt when using the Client/Commissionee generated
              // passcode flow, then we
              // need to implement this callback.
              connectionCallbacks.onCommissionerDeclaration =
                  new MatterCallback<CommissionerDeclaration>() {
                    @Override
                    public void handle(CommissionerDeclaration cd) {
                      Log.i(TAG, "CastingPlayer CommissionerDeclaration message received: ");
                      cd.logDetail();

                      FragmentActivity activity = getActivity();
                      boolean isFixedPasscodeAuthenticationFailure =
                          cd.getErrorCode() == CommissionerDeclaration.CdError.paseAuthFailed
                              && (fixedPasscodeCommissioningSelected
                                  || fixedPasscodePaseFailureObserved
                                  || fixedPasscodeAuthenticationFailed);
                      if (isFixedPasscodeAuthenticationFailure) {
                        handleFixedPasscodeAuthenticationFailure();
                        return;
                      }
                      if (cd.getErrorCode() != CommissionerDeclaration.CdError.noError) {
                        cancelPendingFixedPasscodeFailure();
                      }
                      if (cd.getCancelPasscode()) {
                        cancelPendingFixedPasscodeFailure();
                        fixedPasscodeCommissioningSelected = false;
                        restoreCommissionableData();
                      }
                      if (cd.getFixedPasscodeCommissioningSelected()
                          && supportsFixedPasscodeCommissioning
                          && !fixedPasscodeCommissioningSelected) {
                        synchronized (commissionableDataLock) {
                          if (fragmentStopped) {
                            return;
                          }
                          int discriminator =
                              InitializationExample.commissionableDataProvider
                                  .get()
                                  .getDiscriminator();
                          InitializationExample.commissionableDataProvider
                              .updateCommissionableDataSetupPasscode(
                                  rememberedFixedPasscode, discriminator);
                          fixedPasscodeCommissioningSelected = true;
                          MatterError updateError =
                              CastingApp.getInstance().updateCommissionableDataProvider();
                          if (updateError.hasError()) {
                            InitializationExample.commissionableDataProvider
                                .updateCommissionableDataSetupPasscode(
                                    originalSetupPasscode, originalDiscriminator);
                            fixedPasscodeCommissioningSelected = false;
                            Log.e(
                                TAG,
                                "Failed to configure Fixed Passcode Commissioning: " + updateError);
                            targetCastingPlayer.stopConnecting();
                            return;
                          }
                          fixedPasscodeCommissioningDataConfigured = true;
                          MatterError continueError = targetCastingPlayer.continueConnecting();
                          if (continueError.hasError()) {
                            Log.e(
                                TAG,
                                "Failed to continue Fixed Passcode Commissioning: "
                                    + continueError);
                            targetCastingPlayer.stopConnecting();
                            restoreCommissionableData();
                            return;
                          }
                        }
                      }
                      // Prevent possible NullPointerException. This callback could be called when
                      // this fragment is not attached to its host activity or when the fragment's
                      // lifecycle is not in a valid state for interacting with the activity.
                      if (activity != null && !activity.isFinishing()) {
                        activity.runOnUiThread(
                            () -> {
                              if (cd.getFixedPasscodeCommissioningSelected()
                                  && fixedPasscodeCommissioningSelected) {
                                connectionFragmentStatusTextView.setText(
                                    "Fixed Passcode Commissioning selected by Casting Player. "
                                        + "Continuing with the stored fixed setup Passcode.\n\n");
                              } else {
                                connectionFragmentStatusTextView.setText(
                                    "CommissionerDeclaration message received from Casting Player: \n\n");
                              }
                              if (cd.getCommissionerPasscode()
                                  && !cd.getFixedPasscodeCommissioningSelected()) {

                                displayPasscodeInputDialog(activity);

                                connectionFragmentStatusTextView.setText(
                                    "CommissionerDeclaration message received from Casting Player: A passcode (length "
                                        + cd.getPasscodeLength()
                                        + ") is now displayed for the user by the Casting Player. \n\n");
                              }
                              if (cd.getCancelPasscode()) {
                                if (useCommissionerGeneratedPasscode) {
                                  connectionFragmentStatusTextView.setText(
                                      "CastingPlayer/Commissioner-Generated passcode connection attempt cancelled by the CastingPlayer/Commissioner user. \n\nRoute back to exit. \n\n");
                                } else {
                                  connectionFragmentStatusTextView.setText(
                                      "Connection attempt cancelled by the CastingPlayer/Commissioner user. \n\nRoute back to exit. \n\n");
                                }
                                if (passcodeDialog != null && passcodeDialog.isShowing()) {
                                  passcodeDialog.dismiss();
                                }
                              }
                              if (cd.getErrorCode() != CommissionerDeclaration.CdError.noError) {
                                if (isFixedPasscodeAuthenticationFailure) {
                                  commissionerDeclarationErrorTextView.setText(
                                      "The stored fixed setup Passcode does not match this Casting "
                                          + "Player. Update the stored Passcode or use another "
                                          + "Passcode flow.");
                                } else {
                                  commissionerDeclarationErrorTextView.setText(
                                      "CommissionerDeclaration error from CastingPlayer: "
                                          + cd.getErrorCode().getDescription());
                                }
                              }
                            });
                      }
                    }
                  };

              MatterError err =
                  targetCastingPlayer.verifyOrEstablishConnection(
                      connectionCallbacks, MIN_CONNECTION_TIMEOUT_SEC, idOptions);

              if (err.hasError()) {
                cancelPendingFixedPasscodeFailure();
                restoreCommissionableData();
                getActivity()
                    .runOnUiThread(
                        () -> {
                          connectionFragmentStatusTextView.setText(
                              "Casting Player connection failed due to: " + err + "\n\n");
                        });
              }
            });
  }

  @Override
  public void onStart() {
    super.onStart();
    synchronized (commissionableDataLock) {
      fragmentStopped = false;
    }
  }

  @Override
  public void onStop() {
    super.onStop();
    synchronized (commissionableDataLock) {
      fragmentStopped = true;
      fixedPasscodeCommissioningSelected = false;
    }
    cancelPendingFixedPasscodeFailure();
    // Only stop connection if we are still connecting to the device
    if (targetCastingPlayer.getConnectionState() == CastingPlayer.ConnectionState.CONNECTING) {
      // NOTE, once stopConnecting() is called, the targetCastingPlayer's native object is freed
      MatterError err = targetCastingPlayer.stopConnecting();
      if (err.hasError()) {
        Log.e(
            TAG,
            "Going back before connection finishes but stopConnecting() failed due to: " + err);
      }
    }
    restoreCommissionableData();
  }

  private void restoreCommissionableData() {
    synchronized (commissionableDataLock) {
      if (!fixedPasscodeCommissioningDataConfigured) {
        return;
      }

      InitializationExample.commissionableDataProvider.updateCommissionableDataSetupPasscode(
          originalSetupPasscode, originalDiscriminator);
      MatterError updateError = CastingApp.getInstance().updateCommissionableDataProvider();
      if (updateError.hasError()) {
        Log.e(TAG, "Failed to restore CommissionableData after Fixed Passcode Commissioning");
        return;
      }
      fixedPasscodeCommissioningDataConfigured = false;
    }
  }

  private void handleFixedPasscodeAuthenticationFailure() {
    Runnable pendingFailure;
    synchronized (commissionableDataLock) {
      if (fixedPasscodeAuthenticationFailed) {
        return;
      }
      pendingFailure = pendingFixedPasscodeFailure;
      pendingFixedPasscodeFailure = null;
      fixedPasscodeAuthenticationFailed = true;
      fixedPasscodePaseFailureObserved = true;
      if (rememberedFixedPasscode != null) {
        rejectedFixedPasscodes.put(targetCastingPlayer.getDeviceId(), rememberedFixedPasscode);
      }
      fixedPasscodeCommissioningSelected = false;
      restoreCommissionableData();
    }
    if (pendingFailure != null) {
      mainHandler.removeCallbacks(pendingFailure);
    }

    String message =
        "The stored fixed setup Passcode does not match this Casting Player. "
            + "Update the stored Passcode or use another Passcode flow.";
    Log.e(TAG, message);
    FragmentActivity activity = getActivity();
    if (activity != null && !activity.isFinishing()) {
      activity.runOnUiThread(
          () -> {
            commissionerDeclarationErrorTextView.setText(message);
            commissionerDeclarationErrorTextView.setVisibility(View.VISIBLE);
          });
    }
  }

  private void waitForFixedPasscodeAuthenticationFailureDeclaration(MatterError error) {
    restoreCommissionableData();
    synchronized (commissionableDataLock) {
      if (fixedPasscodeAuthenticationFailed || pendingFixedPasscodeFailure != null) {
        return;
      }

      fixedPasscodePaseFailureObserved = true;
      pendingFixedPasscodeFailure =
          () -> {
            synchronized (commissionableDataLock) {
              pendingFixedPasscodeFailure = null;
              if (fragmentStopped
                  || fixedPasscodeAuthenticationFailed
                  || !fixedPasscodePaseFailureObserved) {
                return;
              }
              fixedPasscodeCommissioningSelected = false;
            }

            String message =
                "Fixed Passcode Commissioning failed due to: "
                    + error
                    + ". Try again or use another Passcode flow.";
            FragmentActivity activity = getActivity();
            if (activity != null && !activity.isFinishing()) {
              commissionerDeclarationErrorTextView.setText(message);
              commissionerDeclarationErrorTextView.setVisibility(View.VISIBLE);
            }
          };
      mainHandler.postDelayed(
          pendingFixedPasscodeFailure, FIXED_PASSCODE_FAILURE_DECLARATION_GRACE_PERIOD_MS);
    }
  }

  private void cancelPendingFixedPasscodeFailure() {
    Runnable pendingFailure;
    synchronized (commissionableDataLock) {
      pendingFailure = pendingFixedPasscodeFailure;
      pendingFixedPasscodeFailure = null;
      fixedPasscodePaseFailureObserved = false;
    }
    if (pendingFailure != null) {
      mainHandler.removeCallbacks(pendingFailure);
    }
  }

  private void displayPasscodeInputDialog(Context context) {
    AlertDialog.Builder builder = new AlertDialog.Builder(context);

    LayoutInflater inflater = LayoutInflater.from(context);
    View dialogView = inflater.inflate(R.layout.custom_passcode_dialog, null);

    // Set up the input dialog with the default passcode
    final EditText input = dialogView.findViewById(R.id.passcode_input);
    input.setText("" + DEFAULT_COMMISSIONER_GENERATED_PASSCODE);

    // Set up the buttons
    builder.setPositiveButton(
        "Continue Connecting",
        new DialogInterface.OnClickListener() {
          @Override
          public void onClick(DialogInterface dialog, int which) {
            String userEnteredPasscode = input.getText().toString();
            Log.i(
                TAG,
                "displayPasscodeInputDialog() user-entered CastingPlayer/Commissioner-Generated passcode: "
                    + userEnteredPasscode);

            // Display the user entered passcode on the screen
            connectionFragmentStatusTextView.setText(
                "Continue Connecting with user-entered CastingPlayer/Commissioner-Generated passcode: "
                    + userEnteredPasscode
                    + "\n\n");

            long passcodeLongValue = DEFAULT_COMMISSIONER_GENERATED_PASSCODE;
            try {
              passcodeLongValue = Long.parseLong(userEnteredPasscode);
              Log.i(
                  TAG,
                  "displayPasscodeInputDialog() User entered CastingPlayer/Commissioner-Generated passcode: "
                      + passcodeLongValue);
            } catch (NumberFormatException nfe) {
              Log.e(
                  TAG,
                  "displayPasscodeInputDialog()User entered CastingPlayer/Commissioner-Generated passcode is not a valid integer. NumberFormatException: "
                      + nfe);
              connectionFragmentStatusTextView.setText(
                  "User entered CastingPlayer/Commissioner-Generated passcode is not a valid integer: "
                      + userEnteredPasscode
                      + "\n\n");
            }

            // Update the CommissionableData DataProvider with the user-entered
            // CastingPlayer / Commissioner-Generated setup passcode. This is mandatory for
            // Commissioner-Generated passcode commissioning since the commissioning session's PAKE
            // verifier needs to be updated with the entered passcode.
            InitializationExample.commissionableDataProvider.updateCommissionableDataSetupPasscode(
                passcodeLongValue, DEFAULT_DISCRIMINATOR_FOR_CGP_FLOW);

            Log.i(TAG, "displayPasscodeInputDialog() calling continueConnecting()");
            connectionFragmentStatusTextView =
                getView().findViewById(R.id.connectionFragmentStatusText);
            connectionFragmentStatusTextView.setText(
                "Continuing to connect with Casting Player with device name: "
                    + targetCastingPlayer.getDeviceName()
                    + "\nCastingPlayer/Commissioner-Generated Setup Passcode: "
                    + InitializationExample.commissionableDataProvider.get().getSetupPasscode()
                    + "\nDiscriminator: "
                    + InitializationExample.commissionableDataProvider.get().getDiscriminator());

            MatterError err = targetCastingPlayer.continueConnecting();

            if (err.hasError()) {
              MatterError finalErr = err;
              getActivity()
                  .runOnUiThread(
                      () -> {
                        connectionFragmentStatusTextView.setText(
                            "Casting Player CONTINUE CONNECTING failed due to: "
                                + finalErr
                                + ". Route back to disconnect & try again. \n\n");
                      });
              Log.e(TAG, "displayPasscodeInputDialog() continueConnecting() failed due to: " + err);
            }
          }
        });

    builder.setNegativeButton(
        "Cancel",
        new DialogInterface.OnClickListener() {
          @Override
          public void onClick(DialogInterface dialog, int which) {
            Log.i(
                TAG,
                "displayPasscodeInputDialog() user cancelled the CastingPlayer/Commissioner-Generated Passcode input dialog");
            connectionFragmentStatusTextView.setText(
                "Connection attempt with Casting Player cancelled by the Casting Client/Commissionee user. \n\nRoute back to disconnect & exit. \n\n");
            dialog.cancel();
          }
        });

    builder.setView(dialogView);
    passcodeDialog = builder.create(); // Store the dialog instance in the passcodeDialog variable
    passcodeDialog.show();
    passcodeDialog
        .getWindow()
        .setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
  }

  /** Interface for notifying the host. */
  public interface Callback {
    /** Notifies listener to trigger transition on completion of connection */
    void handleConnectionComplete(
        CastingPlayer castingPlayer, boolean useCommissionerGeneratedPasscode);
  }
}
