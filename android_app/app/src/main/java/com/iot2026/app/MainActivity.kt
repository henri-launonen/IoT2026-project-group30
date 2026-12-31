package com.iot2026.app

import android.os.Bundle
import com.iot2026.app.ui.benchmark.BenchmarkScreenViewModel
import com.iot2026.app.ui.benchmark.BenchmarkScreen
import com.iot2026.app.ui.benchmark.BenchmarkResultsScreen
import com.iot2026.app.data.model.BenchmarkCommand
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.compose.BackHandler
import androidx.activity.viewModels
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.runtime.collectAsState
import androidx.compose.ui.Modifier
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.runtime.mutableLongStateOf
import kotlinx.coroutines.delay
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import com.iot2026.app.data.benchmark.BenchmarkPublisher
import com.iot2026.app.ui.room.RoomScreen
import com.iot2026.app.ui.room.RoomViewModel
import com.iot2026.app.ui.roomlist.RoomListScreen
import com.iot2026.app.ui.roomlist.RoomListViewModel
import com.iot2026.app.ui.login.LoginScreen
import com.iot2026.app.ui.login.LoginViewModel
import com.iot2026.app.ui.login.LoginState
import com.iot2026.app.ui.theme.Iot2026Theme

class MainActivity : ComponentActivity() {

    private val roomViewModel: RoomViewModel by viewModels {
        viewModelFactory {
            initializer {
                RoomViewModel((application as IotApplication).mqttManager)
            }
        }
    }

    private val roomListViewModel: RoomListViewModel by viewModels {
        viewModelFactory {
            initializer {
                RoomListViewModel((application as IotApplication).mqttManager)
            }
        }
    }

    private val loginViewModel: LoginViewModel by viewModels {
        viewModelFactory {
            initializer {
                LoginViewModel((application as IotApplication).mqttManager)
            }
        }
    }

    private val benchmarkScreenViewModel: BenchmarkScreenViewModel by viewModels {
        viewModelFactory {
            initializer {
                val app = application as IotApplication
                BenchmarkScreenViewModel(BenchmarkPublisher(app.mqttManager), app.mqttManager)
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        setContent {
            Iot2026Theme {
                // Current time is updated every second for heartbeat/offline calculations
                var currentTime by remember { mutableLongStateOf(System.currentTimeMillis()) }
                LaunchedEffect(Unit) {
                    while (true) {
                        currentTime = System.currentTimeMillis()
                        delay(1000)
                    }
                }
                // loginState is collected from LoginViewModel.
                // Determines whether loginScreen is to be displayed
                val loginState by loginViewModel.loginState.collectAsState()
                // selectedRoomId determines whether the room list
                // or a room detail screen is displayed
                var selectedRoomId by rememberSaveable { mutableStateOf<String?>(null) }
                // benchmark determines whether benchmark screens are shown
                var benchmark by rememberSaveable { mutableStateOf(false) }

                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .navigationBarsPadding()
                ) {
                    // Switch for displaying login screen.
                    when (loginState) {
                        LoginState.Success -> {
                            val heartbeats by roomListViewModel.heartbeats.collectAsState()
                            val roomId = selectedRoomId
                            BackHandler(enabled = roomId != null) {
                                selectedRoomId = null
                            }
                            // Display benchmark screen
                            if (benchmark) {
                                BackHandler { benchmark = false }
                                val benchmarkStatuses by roomListViewModel.roomStatuses.collectAsState()
                                val benchmarkPhase by benchmarkScreenViewModel.phase.collectAsState()
                                val results by benchmarkScreenViewModel.results.collectAsState()
                                // Display result screen as soon as a test starts.
                                if (benchmarkPhase != "idle") {
                                    BackHandler { benchmarkScreenViewModel.reset() }
                                    BenchmarkResultsScreen(results, benchmarkPhase, onBack = { benchmarkScreenViewModel.reset() })
                                } else {
                                    BenchmarkScreen(
                                        heartbeats = heartbeats,
                                        roomIds = benchmarkStatuses.keys + heartbeats.keys,
                                        currentTime = currentTime,
                                        onBack = { benchmark = false },
                                        onStart = { scenario, rooms ->
                                            benchmarkScreenViewModel.startBenchmark(
                                                BenchmarkCommand(
                                                    durationMs = 10_000,
                                                    intervalMs = scenario.intervalMs,
                                                    payloadBytes = scenario.payloadBytes
                                                ),
                                                rooms
                                            )
                                        }
                                    )
                                }
                            }
                            // If no room is selected, display the room list screen.
                            else if (roomId == null) {
                                val statuses by roomListViewModel.roomStatuses.collectAsState()
                                RoomListScreen(
                                    heartbeats = heartbeats,
                                    currentTime = currentTime,
                                    roomStatuses = statuses,
                                    onBenchmark = { benchmark = true },
                                    onRoomClick = { selectedRoomId = it }
                                )
                            }
                            // Otherwise, display the room screen of the selected room
                            else {
                                val statuses by roomViewModel.roomStatuses.collectAsState()
                                val readings by roomViewModel.roomReadings.collectAsState()
                                RoomScreen(
                                    currentTime = currentTime,
                                    heartbeat = heartbeats[roomId],
                                    roomId = roomId,
                                    status = statuses[roomId],
                                    readings = readings[roomId].orEmpty().values.toList(),
                                    onBack = { selectedRoomId = null },
                                    onOpenRoom = roomViewModel::openRoom,
                                    onCloseRoom = roomViewModel::closeRoom
                                )
                            }
                        }

                        else -> LoginScreen(
                            onLogin = loginViewModel::login,
                            state = loginState
                        )
                    }
                }
            }
        }
    }
}
