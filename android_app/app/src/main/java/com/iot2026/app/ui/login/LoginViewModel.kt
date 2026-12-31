package com.iot2026.app.ui.login

import androidx.lifecycle.ViewModel
import com.iot2026.app.data.mqtt.MqttManager
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Viewmodel for login screen. Logs in by calling MqttManager.connect with given credentials.
 * Upon connection user is taken into RoomListScreen
 */
class LoginViewModel (
    private val mqttManager: MqttManager
) : ViewModel() {
    private val _loginState = MutableStateFlow<LoginState>(LoginState.Idle)
    val loginState = _loginState.asStateFlow()

    fun login(username: String, password: String) {
        if (_loginState.value == LoginState.Connecting || _loginState.value == LoginState.Success) return
        _loginState.value = LoginState.Connecting

        try {
            mqttManager.connect(username, password) { success ->
                _loginState.value = if (success) {
                    LoginState.Success
                } else {
                    LoginState.Error
                }
            }
        } catch (e: Exception) {
            _loginState.value = LoginState.Error
        }
    }
}

enum class LoginState {
    Idle, Connecting, Success, Error
}
