-- ===========================================================
-- Title		:	usp_ResetDeliveryFailureByManager
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2012-04-18
-- Description	:	
-- ===========================================================
CREATE PROCEDURE dbo.usp_ResetDeliveryFailureByManager
(
	@DeliveryID		BIGINT,
	@SaleID			BIGINT,
	@RecipientPCID	BIGINT
)
AS
BEGIN
	SET NOCOUNT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@DeliveryID, -1) <= 0
				OR	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@RecipientPCID, -1) <= 0	)
			RAISERROR(N'invalid parameter, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X', 16, @ERR_FAILURE, @DeliveryID, @SaleID, @RecipientPCID);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			UPDATE	dbo.Delivery
			SET		JobStatus		= 2,					-- Àç¹è¼Û ÁØºñ
					LastStatusUpdateTime = GETDATE()
			WHERE	DeliveryID		= @DeliveryID
			AND		SaleID			= @SaleID
			AND		RecipientPCID	= @RecipientPCID
			AND		JobStatus		NOT IN (1, 2, 3, 6);	-- ¹è¼Û ÁØºñ, Àç¹è¼Û ÁØºñ, º¸°í Áß, ÅÃ¹è µî·Ï ¼º°ø
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such delivery, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X', 16, @ERR_FAILURE, @DeliveryID, @SaleID, @RecipientPCID);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
